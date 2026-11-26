#include "platform/vita/VitaFtpServer.h"

#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>

#include "net/FtpUtil.h"
#include "platform/vita/VitaHttpClient.h"

namespace odv {

namespace {

constexpr size_t kMaxClients = 4;
constexpr size_t kTransferBuffer = 64 * 1024;

bool sendAll(int s, const void* data, size_t size) {
    const char* p = static_cast<const char*>(data);
    while (size > 0) {
        const int n = sceNetSend(s, p, static_cast<unsigned int>(std::min<size_t>(size, 32 * 1024)), 0);
        if (n <= 0) return false;
        p += n;
        size -= static_cast<size_t>(n);
    }
    return true;
}
bool sendText(int s, const std::string& text) { return sendAll(s, text.data(), text.size()); }

void closeSocket(int& s) {
    if (s < 0) return;
    sceNetSocketClose(s);
    s = -1;
}

SceNetSockaddrIn makeAddress(uint32_t ipHostOrder, uint16_t port) {
    SceNetSockaddrIn a;
    std::memset(&a, 0, sizeof(a));
    a.sin_len = sizeof(a);
    a.sin_family = SCE_NET_AF_INET;
    a.sin_port = sceNetHtons(port);
    a.sin_addr.s_addr = sceNetHtonl(ipHostOrder);
    return a;
}

bool isDirectory(const std::string& path) {
    SceIoStat st;
    if (sceIoGetstat(path.c_str(), &st) < 0) return false;
    return SCE_S_ISDIR(st.st_mode);
}

}  // namespace

struct VitaFtpServer::Client {
    VitaFtpServer* server = nullptr;
    int control = -1;
    int thread = -1;
    std::atomic<bool> done{false};
    // Data connection setup (PASV listening socket, or the PORT address).
    int passive = -1;
    int data = -1;
    bool havePort = false;
    uint32_t portIp = 0;
    uint16_t portPort = 0;
    std::string cwd = "/";
    std::string renameFrom;
    std::string pending;  // received control bytes not yet a full line
};

VitaFtpServer::~VitaFtpServer() { stop(); }

bool VitaFtpServer::start(const std::string& root, std::string& error) {
    if (running_.load()) return true;
    if (!vitaNetworkReady(error)) return false;
    int state = 0;
    if (sceNetCtlInetGetState(&state) < 0 || state != SCE_NETCTL_STATE_CONNECTED) {
        error = "Not connected to Wi-Fi";
        return false;
    }
    SceNetCtlInfo info;
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) < 0 ||
        std::sscanf(info.ip_address, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) {
        error = "No IP address";
        return false;
    }
    ip_ = (a << 24) | (b << 16) | (c << 8) | d;
    root_ = root;
    {
        std::string dir = root_;
        while (!dir.empty() && dir.back() == '/') dir.pop_back();
        sceIoMkdir(dir.c_str(), 0777);
    }

    listenSocket_ = sceNetSocket("odv_ftp_listen", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (listenSocket_ < 0) {
        error = "Cannot open a socket";
        return false;
    }
    const int one = 1;
    sceNetSetsockopt(listenSocket_, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &one, sizeof(one));
    int bindResult = -1;
    for (port_ = kFirstPort; port_ <= kLastPort; ++port_) {
        SceNetSockaddrIn addr = makeAddress(0, static_cast<uint16_t>(port_));
        bindResult = sceNetBind(listenSocket_, reinterpret_cast<SceNetSockaddr*>(&addr), sizeof(addr));
        if (bindResult >= 0) break;
    }
    if (bindResult < 0 || sceNetListen(listenSocket_, 8) < 0) {
        closeSocket(listenSocket_);
        char code[16];
        std::snprintf(code, sizeof(code), "%08X", static_cast<unsigned>(bindResult));
        error = "ports " + std::to_string(kFirstPort) + "-" + std::to_string(kLastPort) + " are all busy (" + code + ")";
        return false;
    }
    quit_ = false;
    thread_ = sceKernelCreateThread("odv_ftp", reinterpret_cast<SceKernelThreadEntry>(&VitaFtpServer::acceptEntry),
                                    0x10000100 + 30, 0x10000, 0, 0x20000, nullptr);
    if (thread_ < 0) {
        closeSocket(listenSocket_);
        error = "Cannot start the FTP thread";
        return false;
    }
    VitaFtpServer* self = this;
    sceKernelStartThread(thread_, sizeof(self), &self);
    running_ = true;
    event("Waiting for a connection");
    return true;
}

void VitaFtpServer::stop() {
    if (!running_.load()) return;
    quit_ = true;
    // Wake every blocked accept/recv: aborted sockets return at once.
    if (listenSocket_ >= 0) sceNetSocketAbort(listenSocket_, 0);
    {
        std::lock_guard<Mutex> lock(m_);
        for (Client* c : clients_) {
            if (c->control >= 0) sceNetSocketAbort(c->control, 0);
            if (c->passive >= 0) sceNetSocketAbort(c->passive, 0);
            if (c->data >= 0) sceNetSocketAbort(c->data, 0);
        }
    }
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    closeSocket(listenSocket_);
    running_ = false;
}

std::string VitaFtpServer::address() const {
    if (!running_.load()) return {};
    char buf[48];
    std::snprintf(buf, sizeof(buf), "ftp://%u.%u.%u.%u:%d", (ip_ >> 24) & 255, (ip_ >> 16) & 255, (ip_ >> 8) & 255, ip_ & 255,
                  port_);
    return buf;
}

std::string VitaFtpServer::lastEvent() const {
    std::lock_guard<Mutex> lock(m_);
    return lastEvent_;
}

void VitaFtpServer::event(const std::string& text) {
    std::lock_guard<Mutex> lock(m_);
    lastEvent_ = text;
}

int VitaFtpServer::acceptEntry(unsigned int, void* argp) {
    (*static_cast<VitaFtpServer**>(argp))->acceptLoop();
    return 0;
}

int VitaFtpServer::clientEntry(unsigned int, void* argp) {
    Client* c = *static_cast<Client**>(argp);
    try {
        c->server->serve(*c);
    } catch (...) {
    }
    closeSocket(c->data);
    closeSocket(c->passive);
    closeSocket(c->control);
    c->server->clientCount_--;
    c->done = true;
    return 0;
}

void VitaFtpServer::acceptLoop() {
    auto reap = [this](bool all) {
        std::vector<Client*> finished;
        {
            std::lock_guard<Mutex> lock(m_);
            for (auto it = clients_.begin(); it != clients_.end();) {
                if (all || (*it)->done.load()) {
                    finished.push_back(*it);
                    it = clients_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (Client* c : finished) {
            if (c->thread >= 0) {
                sceKernelWaitThreadEnd(c->thread, nullptr, nullptr);
                sceKernelDeleteThread(c->thread);
            }
            delete c;
        }
    };
    while (!quit_.load()) {
        SceNetSockaddrIn from;
        unsigned int fromLen = sizeof(from);
        const int s = sceNetAccept(listenSocket_, reinterpret_cast<SceNetSockaddr*>(&from), &fromLen);
        if (quit_.load()) {
            if (s >= 0) sceNetSocketClose(s);
            break;
        }
        reap(false);
        if (s < 0) {
            sceKernelDelayThread(100000);
            continue;
        }
        size_t count;
        {
            std::lock_guard<Mutex> lock(m_);
            count = clients_.size();
        }
        if (count >= kMaxClients) {
            sendText(s, "421 Too many connections\r\n");
            sceNetSocketClose(s);
            continue;
        }
        auto* c = new Client;
        c->server = this;
        c->control = s;
        c->thread = sceKernelCreateThread("odv_ftp_client", reinterpret_cast<SceKernelThreadEntry>(&VitaFtpServer::clientEntry),
                                          0x10000100 + 30, 0x10000, 0, 0x20000, nullptr);
        if (c->thread < 0) {
            sceNetSocketClose(s);
            delete c;
            continue;
        }
        {
            std::lock_guard<Mutex> lock(m_);
            clients_.push_back(c);
        }
        clientCount_++;
        sceKernelStartThread(c->thread, sizeof(c), &c);
    }
    // Stopping: the clients' sockets were aborted, so their threads finish.
    {
        std::lock_guard<Mutex> lock(m_);
        for (Client* c : clients_) {
            if (c->control >= 0) sceNetSocketAbort(c->control, 0);
            if (c->passive >= 0) sceNetSocketAbort(c->passive, 0);
            if (c->data >= 0) sceNetSocketAbort(c->data, 0);
        }
    }
    reap(true);
}

void VitaFtpServer::serve(Client& c) {
    if (!sendText(c.control, "220 osu!vita FTP: Profile Pictures\r\n")) return;
    event("Connected");

    auto reply = [&](const std::string& text) { return sendText(c.control, text + "\r\n"); };
    auto real = [&](const std::string& virtualPath) { return net::ftpRealPath(root_, virtualPath); };

    // Opens the data connection set up by PASV/EPSV or PORT.
    auto openData = [&]() -> bool {
        if (c.passive >= 0) {
            SceNetSockaddrIn from;
            unsigned int len = sizeof(from);
            c.data = sceNetAccept(c.passive, reinterpret_cast<SceNetSockaddr*>(&from), &len);
            closeSocket(c.passive);
            return c.data >= 0;
        }
        if (c.havePort) {
            c.havePort = false;
            c.data = sceNetSocket("odv_ftp_data", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
            if (c.data < 0) return false;
            SceNetSockaddrIn to = makeAddress(c.portIp, c.portPort);
            if (sceNetConnect(c.data, reinterpret_cast<SceNetSockaddr*>(&to), sizeof(to)) < 0) {
                closeSocket(c.data);
                return false;
            }
            return true;
        }
        return false;
    };
    auto openPassive = [&]() -> int {  // the port, or -1
        closeSocket(c.passive);
        c.passive = sceNetSocket("odv_ftp_pasv", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
        if (c.passive < 0) return -1;
        SceNetSockaddrIn addr = makeAddress(0, 0);
        if (sceNetBind(c.passive, reinterpret_cast<SceNetSockaddr*>(&addr), sizeof(addr)) < 0 || sceNetListen(c.passive, 1) < 0) {
            closeSocket(c.passive);
            return -1;
        }
        SceNetSockaddrIn bound;
        unsigned int len = sizeof(bound);
        if (sceNetGetsockname(c.passive, reinterpret_cast<SceNetSockaddr*>(&bound), &len) < 0) {
            closeSocket(c.passive);
            return -1;
        }
        return sceNetNtohs(bound.sin_port);
    };

    std::unique_ptr<char[]> buffer(new char[kTransferBuffer]);
    char recvBuf[1024];
    for (;;) {
        // One command line.
        size_t eol;
        while ((eol = c.pending.find('\n')) == std::string::npos) {
            if (quit_.load()) return;
            const int n = sceNetRecv(c.control, recvBuf, sizeof(recvBuf), 0);
            if (n <= 0) return;
            c.pending.append(recvBuf, static_cast<size_t>(n));
            if (c.pending.size() > 4096) return;  // not FTP
        }
        const net::FtpCommand cmd = net::parseFtpCommand(c.pending.substr(0, eol));
        c.pending.erase(0, eol + 1);
        if (quit_.load()) return;
        const std::string& v = cmd.verb;

        if (v == "USER") reply("331 Any password will do");
        else if (v == "PASS") reply("230 Logged in");
        else if (v == "SYST") reply("215 UNIX Type: L8");
        else if (v == "FEAT") sendText(c.control, "211-Features:\r\n SIZE\r\n UTF8\r\n EPSV\r\n PASV\r\n211 End\r\n");
        else if (v == "OPTS") reply("200 OK");
        else if (v == "NOOP") reply("200 OK");
        else if (v == "TYPE" || v == "MODE" || v == "STRU") reply("200 OK");
        else if (v == "PWD" || v == "XPWD") reply("257 \"" + c.cwd + "\" is the current directory");
        else if (v == "CWD" || v == "XCWD" || v == "CDUP" || v == "XCUP") {
            const std::string target = net::ftpResolve(c.cwd, v == "CDUP" || v == "XCUP" ? ".." : cmd.arg);
            if (target == "/" || isDirectory(real(target))) {
                c.cwd = target;
                reply("250 OK");
            } else {
                reply("550 No such directory");
            }
        } else if (v == "PASV") {
            const int port = openPassive();
            if (port < 0) reply("425 Cannot open a data port");
            else sendText(c.control, net::ftpPasvReply(ip_, static_cast<uint16_t>(port)));
        } else if (v == "EPSV") {
            const int port = openPassive();
            if (port < 0) reply("425 Cannot open a data port");
            else reply("229 Entering Extended Passive Mode (|||" + std::to_string(port) + "|)");
        } else if (v == "PORT") {
            closeSocket(c.passive);
            if (net::parseFtpPortArgument(cmd.arg, c.portIp, c.portPort)) {
                c.havePort = true;
                reply("200 OK");
            } else {
                reply("501 Bad PORT");
            }
        } else if (v == "LIST" || v == "NLST") {
            std::string arg = cmd.arg;
            while (!arg.empty() && arg[0] == '-') {  // "-a", "-la": options, not a path
                const size_t sp = arg.find(' ');
                arg = sp == std::string::npos ? std::string() : arg.substr(sp + 1);
            }
            const std::string dir = real(net::ftpResolve(c.cwd, arg));
            const SceUID fd = sceIoDopen(dir.c_str());
            if (fd < 0) {
                closeSocket(c.passive);
                reply("550 No such directory");
                continue;
            }
            std::string listing;
            SceIoDirent e;
            while (sceIoDread(fd, &e) > 0) {
                const bool isDir = SCE_S_ISDIR(e.d_stat.st_mode);
                if (v == "NLST") listing += std::string(e.d_name) + "\r\n";
                else
                    listing += net::ftpListLine(e.d_name, isDir, isDir ? 0 : static_cast<int64_t>(e.d_stat.st_size),
                                                e.d_stat.st_mtime.year, e.d_stat.st_mtime.month, e.d_stat.st_mtime.day,
                                                e.d_stat.st_mtime.hour, e.d_stat.st_mtime.minute);
            }
            sceIoDclose(fd);
            reply("150 Here comes the listing");
            if (!openData()) {
                reply("425 No data connection");
                continue;
            }
            sendText(c.data, listing);
            closeSocket(c.data);
            reply("226 Done");
        } else if (v == "SIZE") {
            SceIoStat st;
            if (sceIoGetstat(real(net::ftpResolve(c.cwd, cmd.arg)).c_str(), &st) < 0 || SCE_S_ISDIR(st.st_mode)) reply("550 No such file");
            else reply("213 " + std::to_string(static_cast<long long>(st.st_size)));
        } else if (v == "RETR") {
            const std::string path = real(net::ftpResolve(c.cwd, cmd.arg));
            const SceUID fd = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
            if (fd < 0) {
                closeSocket(c.passive);
                reply("550 No such file");
                continue;
            }
            reply("150 Sending");
            bool ok = openData();
            if (ok) {
                int n;
                while ((n = sceIoRead(fd, buffer.get(), kTransferBuffer)) > 0)
                    if (!sendAll(c.data, buffer.get(), static_cast<size_t>(n))) {
                        ok = false;
                        break;
                    }
                if (n < 0) ok = false;
            }
            sceIoClose(fd);
            closeSocket(c.data);
            reply(ok ? "226 Done" : "426 Transfer failed");
        } else if (v == "STOR" || v == "APPE") {
            const std::string virtualPath = net::ftpResolve(c.cwd, cmd.arg);
            const std::string path = real(virtualPath);
            if (virtualPath == "/") {
                closeSocket(c.passive);
                reply("553 Bad file name");
                continue;
            }
            const int flags = SCE_O_WRONLY | SCE_O_CREAT | (v == "APPE" ? SCE_O_APPEND : SCE_O_TRUNC);
            const SceUID fd = sceIoOpen(path.c_str(), flags, 0777);
            if (fd < 0) {
                closeSocket(c.passive);
                reply("553 Cannot write the file");
                continue;
            }
            reply("150 Receiving");
            bool ok = openData();
            if (ok) {
                for (;;) {
                    const int n = sceNetRecv(c.data, buffer.get(), kTransferBuffer, 0);
                    if (n == 0) break;  // the client closed: the whole file is here
                    if (n < 0 || sceIoWrite(fd, buffer.get(), static_cast<unsigned int>(n)) != n) {
                        ok = false;
                        break;
                    }
                }
            }
            sceIoClose(fd);
            closeSocket(c.data);
            if (!ok) sceIoRemove(path.c_str());  // no half pictures
            else {
                const size_t slash = virtualPath.rfind('/');
                event("Received " + virtualPath.substr(slash + 1));
                changes_++;
            }
            reply(ok ? "226 Done" : "426 Transfer failed");
        } else if (v == "DELE") {
            const std::string virtualPath = net::ftpResolve(c.cwd, cmd.arg);
            if (virtualPath != "/" && sceIoRemove(real(virtualPath).c_str()) >= 0) {
                changes_++;
                event("Deleted " + virtualPath.substr(virtualPath.rfind('/') + 1));
                reply("250 Deleted");
            } else {
                reply("550 Cannot delete");
            }
        } else if (v == "MKD" || v == "XMKD") {
            const std::string virtualPath = net::ftpResolve(c.cwd, cmd.arg);
            if (virtualPath != "/" && sceIoMkdir(real(virtualPath).c_str(), 0777) >= 0) reply("257 \"" + virtualPath + "\" created");
            else reply("550 Cannot create the folder");
        } else if (v == "RMD" || v == "XRMD") {
            const std::string virtualPath = net::ftpResolve(c.cwd, cmd.arg);
            if (virtualPath != "/" && sceIoRmdir(real(virtualPath).c_str()) >= 0) {
                changes_++;
                reply("250 Removed");
            } else {
                reply("550 Cannot remove the folder");
            }
        } else if (v == "RNFR") {
            c.renameFrom = net::ftpResolve(c.cwd, cmd.arg);
            reply("350 Ready for RNTO");
        } else if (v == "RNTO") {
            const std::string to = net::ftpResolve(c.cwd, cmd.arg);
            if (!c.renameFrom.empty() && c.renameFrom != "/" && to != "/" &&
                sceIoRename(real(c.renameFrom).c_str(), real(to).c_str()) >= 0) {
                changes_++;
                reply("250 Renamed");
            } else {
                reply("550 Cannot rename");
            }
            c.renameFrom.clear();
        } else if (v == "QUIT") {
            reply("221 Bye");
            return;
        } else {
            reply("502 Not implemented");
        }
    }
}

} // namespace odv
