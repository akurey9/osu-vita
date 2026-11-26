#pragma once
// osu!vita's built-in FTP server: while the profile screen is open, a PC on the same Wi-Fi can open
// ftp://<vita-ip>:1340 in its file manager (or any FTP client) and drag pictures in. Only one folder is
// shared (the "Profile Pictures" folder): paths cannot leave it. Anonymous login; passive (PASV/EPSV)
// and active (PORT) transfers; up to 4 clients at once.

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "platform/Mutex.h"

namespace odv {

class VitaFtpServer {
public:
    // The first free port of 1340..1349 (1337 is often taken by plugins such as vitacompanion's FTP).
    static constexpr int kFirstPort = 1340, kLastPort = 1349;
    int port() const { return port_; }

    ~VitaFtpServer();
    // Starts serving `root` (a folder ending in '/'); false with `error` set when it cannot.
    bool start(const std::string& root, std::string& error);
    void stop();
    bool running() const { return running_.load(); }
    // "ftp://192.168.1.20:1340" (empty when not running).
    std::string address() const;
    // Counts finished uploads, deletions and renames: when it changes, the folder's contents changed.
    int changes() const { return changes_.load(); }
    // The latest event for the screen ("Received avatar.png"), and how many clients are connected.
    std::string lastEvent() const;
    int clients() const { return clientCount_.load(); }

private:
    struct Client;
    std::string root_;
    uint32_t ip_ = 0;  // host order
    int port_ = kFirstPort;
    int listenSocket_ = -1;
    int thread_ = -1;
    std::atomic<bool> running_{false}, quit_{false};
    std::atomic<int> changes_{0}, clientCount_{0};
    mutable Mutex m_;
    std::string lastEvent_;
    std::vector<Client*> clients_;

    static int acceptEntry(unsigned int, void* argp);
    static int clientEntry(unsigned int, void* argp);
    void acceptLoop();
    void serve(Client& c);
    void event(const std::string& text);
};

} // namespace odv
