#pragma once
// Platform-independent HTTP pieces for the beatmap downloader: URL parsing and encoding, building a
// GET request, and an incremental HTTP/1.1 response parser (status, headers, Content-Length or
// chunked bodies). The Vita transport (OpenSSL over sockets) is platform/vita/VitaHttpClient.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace odv::net {

struct Url {
    std::string scheme;  // "https" or "http"
    std::string host;
    int port = 0;
    std::string target = "/";  // path and query

    static std::optional<Url> parse(const std::string& text);
    // A Location header resolved against this URL (absolute, or a path).
    std::optional<Url> resolve(const std::string& location) const;
    std::string toString() const;
};

// application/x-www-form-urlencoded style percent-encoding of a query value (RFC 3986 unreserved kept).
std::string urlEncode(const std::string& s);
// "?a=1&b=x%20y" from ordered pairs.
std::string queryString(const std::vector<std::pair<std::string, std::string>>& params);

std::string buildGetRequest(const Url& url, const std::vector<std::pair<std::string, std::string>>& headers);

// Feed it the bytes read from the connection; body bytes go to the sink as they are decoded.
class ResponseParser {
public:
    using Sink = std::function<bool(const uint8_t* data, size_t size)>;  // false aborts
    explicit ResponseParser(Sink sink) : sink_(std::move(sink)) {}

    // Returns false on a malformed response or when the sink aborted.
    bool feed(const uint8_t* data, size_t size);
    // The connection closed: a body without a length ends here.
    void finishAtEof();

    bool headersDone() const { return state_ > State::Headers; }
    bool complete() const { return state_ == State::Done; }
    int status() const { return status_; }
    std::optional<std::string> header(const std::string& lowercaseName) const;
    std::optional<uint64_t> contentLength() const { return contentLength_; }
    uint64_t bodyBytes() const { return bodyBytes_; }

private:
    enum class State { StatusLine, Headers, Body, ChunkSize, ChunkData, ChunkDataEnd, Trailers, Done, Error };
    Sink sink_;
    State state_ = State::StatusLine;
    std::string line_;
    int status_ = 0;
    std::map<std::string, std::string> headers_;
    std::optional<uint64_t> contentLength_;
    bool chunked_ = false;
    uint64_t remaining_ = 0;
    uint64_t bodyBytes_ = 0;

    bool takeLine(const uint8_t*& p, const uint8_t* end, std::string& out);
    bool emit(const uint8_t* data, size_t size);
};

} // namespace odv::net
