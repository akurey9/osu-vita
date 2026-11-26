#pragma once
// HTTPS GET for the beatmap downloader: OpenSSL 1.1.1 (VitaSDK) over newlib sockets. The server
// certificate is verified against the bundled Mozilla CA list (app0:assets/cacert.pem) and the host
// name; redirects are followed (up to 5); a cancel flag and a progress callback are honoured.

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "net/Http.h"

namespace odv {

// Loads and starts the Vita network modules (once per process); false with a message if they cannot start.
bool vitaNetworkReady(std::string& error);

struct HttpResult {
    int status = 0;     // the final HTTP status (0: no response)
    std::string error;  // empty on success
    bool cancelled = false;
    bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

class VitaHttpClient {
public:
    // Loads the network modules (once per process) and reads the CA bundle. False with an error message
    // when the Vita has no network support available.
    bool init(const std::string& caBundlePath, std::string& error);
    // Whether the Vita is connected to a network (sceNetCtlInetGetState).
    static bool connected();

    using Progress = std::function<void(uint64_t received, std::optional<uint64_t> total)>;
    // Streams a 2xx body to `sink` (false from it aborts).
    HttpResult get(const std::string& url, const net::ResponseParser::Sink& sink, const Progress& progress = {},
                   const std::atomic<bool>* cancel = nullptr);
    // A small body (an API response, an image), at most maxBytes.
    HttpResult getText(const std::string& url, std::string& out, size_t maxBytes, const std::atomic<bool>* cancel = nullptr);

    ~VitaHttpClient();

private:
    void* ctx_ = nullptr;  // SSL_CTX
    HttpResult getOnce(const net::Url& url, const net::ResponseParser::Sink& sink, const Progress& progress,
                       const std::atomic<bool>* cancel, std::string& redirect);
};

} // namespace odv
