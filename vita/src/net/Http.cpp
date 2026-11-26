#include "net/Http.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace odv::net {

namespace {
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}
} // namespace

std::optional<Url> Url::parse(const std::string& text) {
    const size_t sep = text.find("://");
    if (sep == std::string::npos) return std::nullopt;
    Url u;
    u.scheme = lower(text.substr(0, sep));
    if (u.scheme != "https" && u.scheme != "http") return std::nullopt;
    const size_t hostStart = sep + 3;
    const size_t pathStart = text.find_first_of("/?#", hostStart);
    std::string authority = text.substr(hostStart, pathStart == std::string::npos ? std::string::npos : pathStart - hostStart);
    if (const size_t at = authority.rfind('@'); at != std::string::npos) authority = authority.substr(at + 1);
    u.port = u.scheme == "https" ? 443 : 80;
    if (const size_t colon = authority.rfind(':'); colon != std::string::npos && authority.find(']') == std::string::npos) {
        const int port = std::atoi(authority.c_str() + colon + 1);
        if (port <= 0 || port > 65535) return std::nullopt;
        u.port = port;
        authority = authority.substr(0, colon);
    }
    if (authority.empty()) return std::nullopt;
    u.host = lower(authority);
    if (pathStart != std::string::npos) {
        std::string target = text.substr(pathStart);
        if (const size_t hash = target.find('#'); hash != std::string::npos) target = target.substr(0, hash);
        if (target.empty() || target[0] == '?') target = "/" + target;
        u.target = target;
    }
    return u;
}

std::optional<Url> Url::resolve(const std::string& location) const {
    if (location.find("://") != std::string::npos) return parse(location);
    if (location.rfind("//", 0) == 0) return parse(scheme + ":" + location);
    Url u = *this;
    if (!location.empty() && location[0] == '/') {
        u.target = location;
    } else {
        const size_t slash = target.find_last_of('/', target.find('?'));
        u.target = (slash == std::string::npos ? std::string("/") : target.substr(0, slash + 1)) + location;
    }
    return u;
}

std::string Url::toString() const {
    const bool defaultPort = (scheme == "https" && port == 443) || (scheme == "http" && port == 80);
    return scheme + "://" + host + (defaultPort ? std::string() : ":" + std::to_string(port)) + target;
}

std::string urlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string queryString(const std::vector<std::pair<std::string, std::string>>& params) {
    std::string out;
    for (const auto& [k, v] : params) {
        out += out.empty() ? '?' : '&';
        out += urlEncode(k) + "=" + urlEncode(v);
    }
    return out;
}

std::string buildGetRequest(const Url& url, const std::vector<std::pair<std::string, std::string>>& headers) {
    const bool defaultPort = (url.scheme == "https" && url.port == 443) || (url.scheme == "http" && url.port == 80);
    std::string r = "GET " + url.target + " HTTP/1.1\r\nHost: " + url.host + (defaultPort ? "" : ":" + std::to_string(url.port)) +
                    "\r\nConnection: close\r\nAccept-Encoding: identity\r\n";
    for (const auto& [k, v] : headers) r += k + ": " + v + "\r\n";
    return r + "\r\n";
}

std::optional<std::string> ResponseParser::header(const std::string& name) const {
    auto it = headers_.find(name);
    return it == headers_.end() ? std::nullopt : std::optional<std::string>(it->second);
}

bool ResponseParser::takeLine(const uint8_t*& p, const uint8_t* end, std::string& out) {
    while (p < end) {
        const char c = static_cast<char>(*p++);
        if (c == '\n') {
            if (!line_.empty() && line_.back() == '\r') line_.pop_back();
            out.swap(line_);
            line_.clear();
            return true;
        }
        line_ += c;
        if (line_.size() > 16384) {  // a header line this long is not HTTP
            state_ = State::Error;
            return false;
        }
    }
    return false;
}

bool ResponseParser::emit(const uint8_t* data, size_t size) {
    bodyBytes_ += size;
    if (sink_ && size > 0 && !sink_(data, size)) {
        state_ = State::Error;
        return false;
    }
    return true;
}

bool ResponseParser::feed(const uint8_t* data, size_t size) {
    const uint8_t* p = data;
    const uint8_t* end = data + size;
    std::string line;
    while (p < end || state_ == State::Body) {
        switch (state_) {
            case State::StatusLine:
                if (!takeLine(p, end, line)) return state_ != State::Error;
                // "HTTP/1.1 200 OK"
                if (line.rfind("HTTP/", 0) != 0 || line.size() < 12) {
                    state_ = State::Error;
                    return false;
                }
                status_ = std::atoi(line.c_str() + 9);
                state_ = State::Headers;
                break;
            case State::Headers: {
                if (!takeLine(p, end, line)) return state_ != State::Error;
                if (line.empty()) {
                    if (status_ >= 100 && status_ < 200) {  // an interim response: another status line follows
                        headers_.clear();
                        state_ = State::StatusLine;
                        break;
                    }
                    const auto te = header("transfer-encoding");
                    chunked_ = te && lower(*te).find("chunked") != std::string::npos;
                    if (const auto cl = header("content-length"); cl && !chunked_)
                        contentLength_ = static_cast<uint64_t>(std::strtoull(cl->c_str(), nullptr, 10));
                    if (status_ == 204 || status_ == 304) state_ = State::Done;
                    else if (chunked_) state_ = State::ChunkSize;
                    else {
                        state_ = State::Body;
                        remaining_ = contentLength_.value_or(0);
                        if (contentLength_ && *contentLength_ == 0) state_ = State::Done;
                    }
                    break;
                }
                const size_t colon = line.find(':');
                if (colon != std::string::npos) headers_[lower(trim(line.substr(0, colon)))] = trim(line.substr(colon + 1));
                break;
            }
            case State::Body: {
                if (p >= end) return true;
                size_t n = static_cast<size_t>(end - p);
                if (contentLength_) n = static_cast<size_t>(std::min<uint64_t>(n, remaining_));
                if (!emit(p, n)) return false;
                p += n;
                if (contentLength_) {
                    remaining_ -= n;
                    if (remaining_ == 0) state_ = State::Done;
                }
                break;
            }
            case State::ChunkSize: {
                if (!takeLine(p, end, line)) return state_ != State::Error;
                char* stop = nullptr;
                remaining_ = std::strtoull(line.c_str(), &stop, 16);
                if (stop == line.c_str()) {
                    state_ = State::Error;
                    return false;
                }
                state_ = remaining_ == 0 ? State::Trailers : State::ChunkData;
                break;
            }
            case State::ChunkData: {
                const size_t n = static_cast<size_t>(std::min<uint64_t>(static_cast<uint64_t>(end - p), remaining_));
                if (!emit(p, n)) return false;
                p += n;
                remaining_ -= n;
                if (remaining_ == 0) state_ = State::ChunkDataEnd;
                break;
            }
            case State::ChunkDataEnd:
                if (!takeLine(p, end, line)) return state_ != State::Error;
                state_ = State::ChunkSize;
                break;
            case State::Trailers:
                if (!takeLine(p, end, line)) return state_ != State::Error;
                if (line.empty()) state_ = State::Done;
                break;
            case State::Done: return true;
            case State::Error: return false;
        }
    }
    return state_ != State::Error;
}

void ResponseParser::finishAtEof() {
    if (state_ == State::Body && !contentLength_) state_ = State::Done;
}

} // namespace odv::net
