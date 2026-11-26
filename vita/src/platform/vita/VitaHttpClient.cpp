// OpenSSL over newlib sockets (psp2/net) for HTTPS on the Vita.

#include "platform/vita/VitaHttpClient.h"

#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/io/fcntl.h>
#include <psp2/sysmodule.h>
#include <psp2/kernel/rng.h>
#include <openssl/pem.h>
#include <openssl/rand.h>

#include <netdb.h>
#include <netinet/in.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstring>
#include <malloc.h>

namespace odv {

bool vitaNetworkReady(std::string& error);

namespace {

const char* kUserAgent = "Chrome/Android";  // BeatmapDownloader's User-Agent

bool networkReady(std::string& error) { return vitaNetworkReady(error); }

}  // namespace

bool vitaNetworkReady(std::string& error) {
    static int state = 0;  // 0 not tried, 1 ready, -1 failed
    if (state == 1) return true;
    if (state == -1) {
        error = "The network module could not start";
        return false;
    }
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    static uint8_t netMemory[1024 * 1024];
    SceNetInitParam param;
    param.memory = netMemory;
    param.size = sizeof(netMemory);
    param.flags = 0;
    const int r = sceNetInit(&param);
    if (r < 0 && r != static_cast<int>(0x80410110) /* SCE_NET_ERROR_EBUSY: already initialised */) {
        state = -1;
        error = "The network module could not start";
        return false;
    }
    sceNetCtlInit();
    state = 1;
    return true;
}

namespace {

// newlib sockets (its setsockopt turns SO_RCVTIMEO's timeval into the microseconds sceNet wants). OpenSSL
// reads and writes them through its own socket BIO (SSL_set_fd).
struct Connection {
    int fd = -1;
    SSL* ssl = nullptr;
    ~Connection() {
        if (ssl) {
            SSL_shutdown(ssl);
            SSL_free(ssl);
        }
        if (fd >= 0) close(fd);
    }
};

int connectTcp(const std::string& host, int port, std::string& error) {
    addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
        error = "Cannot find " + host;
        return -1;
    }
    int fd = -1;
    for (addrinfo* a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        timeval tv{15, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) error = "Cannot connect to " + host;
    return fd;
}

// OpenSSL is built to take its seed from the OS (/dev/urandom, getrandom), which the Vita does not have,
// so its random generator never started and every handshake failed. It is fed the kernel's random
// numbers instead, before each connection (that also covers its periodic reseeds).
void seedRandom() {
    unsigned char seed[64];
    for (size_t i = 0; i < sizeof(seed); i += 32) sceKernelGetRandomNumber(seed + i, 32);
    RAND_seed(seed, sizeof(seed));
}

std::string openSslReason() {
    const unsigned long e = ERR_get_error();
    ERR_clear_error();
    if (e == 0) return {};
    char buf[160];
    ERR_error_string_n(e, buf, sizeof(buf));
    return buf;
}

} // namespace

bool VitaHttpClient::init(const std::string& caBundlePath, std::string& error) {
    if (ctx_) return true;
    if (!networkReady(error)) return false;
    seedRandom();
    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) {
        error = "TLS is not available";
        return false;
    }
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    // The bundle is read with sceIo and handed to OpenSSL from memory: OpenSSL's own file loading
    // (SSL_CTX_load_verify_locations, fopen) failed on app0: on hardware.
    std::string pem;
    {
        const SceUID fd = sceIoOpen(caBundlePath.c_str(), SCE_O_RDONLY, 0);
        if (fd >= 0) {
            char buf[16384];
            int n;
            while ((n = sceIoRead(fd, buf, sizeof(buf))) > 0) pem.append(buf, static_cast<size_t>(n));
            sceIoClose(fd);
        }
    }
    int loaded = 0;
    if (!pem.empty()) {
        BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
        X509_STORE* store = SSL_CTX_get_cert_store(ctx);
        while (bio) {
            X509* cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
            if (!cert) break;
            if (X509_STORE_add_cert(store, cert) == 1) ++loaded;
            X509_free(cert);
        }
        ERR_clear_error();  // the end of the bundle leaves a "no start line" error behind
        if (bio) BIO_free(bio);
    }
    if (loaded == 0) {
        SSL_CTX_free(ctx);
        error = pem.empty() ? "The certificate list is missing (" + caBundlePath + ")"
                            : "The certificate list could not be read (" + caBundlePath + ")";
        return false;
    }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
    ctx_ = ctx;
    return true;
}

VitaHttpClient::~VitaHttpClient() {
    if (ctx_) SSL_CTX_free(static_cast<SSL_CTX*>(ctx_));
}

bool VitaHttpClient::connected() {
    int state = 0;
    return sceNetCtlInetGetState(&state) >= 0 && state == SCE_NETCTL_STATE_CONNECTED;
}

HttpResult VitaHttpClient::getOnce(const net::Url& url, const net::ResponseParser::Sink& sink, const Progress& progress,
                                   const std::atomic<bool>* cancel, std::string& redirect) {
    HttpResult result;
    Connection c;
    c.fd = connectTcp(url.host, url.port, result.error);
    if (c.fd < 0) return result;

    const bool tls = url.scheme == "https";
    if (tls) {
        if (RAND_status() != 1) seedRandom();
        ERR_clear_error();
        c.ssl = SSL_new(static_cast<SSL_CTX*>(ctx_));
        if (!c.ssl || SSL_set_fd(c.ssl, c.fd) != 1) {
            // With the memory left in the C heap (128 MiB block): an allocation failure shows here.
            const struct mallinfo mi = mallinfo();
            const long freeKb = static_cast<long>((128u * 1024 * 1024 - mi.arena + mi.fordblks) / 1024);
            result.error = "TLS is not available (" + openSslReason() + "; " + std::to_string(freeKb / 1024) + " MB free)";
            return result;
        }
        SSL_set_tlsext_host_name(c.ssl, url.host.c_str());  // SNI
        SSL_set1_host(c.ssl, url.host.c_str());             // the certificate must name this host
        const int r = SSL_connect(c.ssl);
        if (r != 1) {
            const long verify = SSL_get_verify_result(c.ssl);
            const int code = SSL_get_error(c.ssl, r);
            std::string reason = openSslReason();
            if (reason.empty()) reason = code == SSL_ERROR_SYSCALL ? "no answer from the server" : "error " + std::to_string(code);
            result.error = verify != X509_V_OK ? std::string("Certificate rejected: ") + X509_verify_cert_error_string(verify)
                                               : "Secure connection to " + url.host + " failed (" + reason + ")";
            return result;
        }
    }

    const std::string request = net::buildGetRequest(url, {{"User-Agent", kUserAgent}, {"Accept", "*/*"}});
    size_t sent = 0;
    while (sent < request.size()) {
        const int n = tls ? SSL_write(c.ssl, request.data() + sent, static_cast<int>(request.size() - sent))
                          : static_cast<int>(send(c.fd, request.data() + sent, request.size() - sent, 0));
        if (n <= 0) {
            result.error = "Sending the request failed";
            return result;
        }
        sent += static_cast<size_t>(n);
    }

    net::ResponseParser* parserPtr = nullptr;
    net::ResponseParser parser([&](const uint8_t* data, size_t size) {
        if (cancel && cancel->load()) return false;
        const int status = parserPtr->status();
        if (status >= 200 && status < 300) {
            if (sink && !sink(data, size)) return false;
            if (progress) progress(parserPtr->bodyBytes(), parserPtr->contentLength());
        }
        return true;  // redirect and error bodies are dropped
    });
    parserPtr = &parser;

    uint8_t buffer[16384];
    for (;;) {
        if (cancel && cancel->load()) {
            result.cancelled = true;
            result.error = "Cancelled";
            return result;
        }
        const int n = tls ? SSL_read(c.ssl, buffer, sizeof(buffer)) : static_cast<int>(recv(c.fd, buffer, sizeof(buffer), 0));
        if (n <= 0) {
            parser.finishAtEof();
            break;
        }
        if (!parser.feed(buffer, static_cast<size_t>(n))) {
            if (cancel && cancel->load()) {
                result.cancelled = true;
                result.error = "Cancelled";
            } else {
                result.error = "The download was interrupted";
            }
            result.status = parser.status();
            return result;
        }
        if (parser.complete()) break;
    }
    result.status = parser.status();
    if (!parser.headersDone()) {
        result.error = "No response from " + url.host;
        return result;
    }
    if (result.status >= 300 && result.status < 400) {
        if (auto location = parser.header("location")) redirect = *location;
        return result;
    }
    if (!parser.complete()) {
        result.error = "The connection closed early";
        return result;
    }
    if (result.status < 200 || result.status >= 300) result.error = "The server answered " + std::to_string(result.status);
    return result;
}

HttpResult VitaHttpClient::get(const std::string& urlText, const net::ResponseParser::Sink& sink, const Progress& progress,
                               const std::atomic<bool>* cancel) {
    HttpResult result;
    if (!ctx_) {
        result.error = "The network is not ready";
        return result;
    }
    if (!connected()) {
        result.error = "Not connected to a network";
        return result;
    }
    auto url = net::Url::parse(urlText);
    if (!url) {
        result.error = "Bad address";
        return result;
    }
    for (int hop = 0; hop < 6; ++hop) {
        std::string redirect;
        result = getOnce(*url, sink, progress, cancel, redirect);
        if (redirect.empty()) return result;
        auto next = url->resolve(redirect);
        if (!next) {
            result.error = "Bad redirect";
            return result;
        }
        url = next;
    }
    result.error = "Too many redirects";
    return result;
}

HttpResult VitaHttpClient::getText(const std::string& url, std::string& out, size_t maxBytes, const std::atomic<bool>* cancel) {
    out.clear();
    HttpResult r = get(url, [&](const uint8_t* data, size_t size) {
        if (out.size() + size > maxBytes) return false;
        out.append(reinterpret_cast<const char*>(data), size);
        return true;
    }, {}, cancel);
    if (!r.ok() && r.error.empty()) r.error = "The response was too large";
    return r;
}

} // namespace odv
