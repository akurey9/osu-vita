#include "net/FtpUtil.h"

#include <cctype>
#include <cstdio>
#include <vector>

namespace odv::net {

FtpCommand parseFtpCommand(const std::string& line) {
    std::string s = line;
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
    FtpCommand c;
    const size_t space = s.find(' ');
    c.verb = s.substr(0, space);
    for (char& ch : c.verb) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (space != std::string::npos) c.arg = s.substr(space + 1);
    return c;
}

std::string ftpResolve(const std::string& cwd, const std::string& arg) {
    std::vector<std::string> parts;
    auto walk = [&](const std::string& path) {
        size_t i = 0;
        while (i <= path.size()) {
            size_t j = path.find_first_of("/\\", i);
            if (j == std::string::npos) j = path.size();
            const std::string part = path.substr(i, j - i);
            if (part == "..") {
                if (!parts.empty()) parts.pop_back();
            } else if (!part.empty() && part != ".") {
                parts.push_back(part);
            }
            i = j + 1;
        }
    };
    const bool absolute = !arg.empty() && (arg[0] == '/' || arg[0] == '\\');
    if (!absolute) walk(cwd);
    walk(arg);
    std::string out;
    for (const std::string& p : parts) out += "/" + p;
    return out.empty() ? "/" : out;
}

std::string ftpRealPath(const std::string& root, const std::string& virtualPath) {
    std::string base = root;
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (virtualPath == "/" || virtualPath.empty()) return base;
    return base + virtualPath;
}

std::string ftpListLine(const std::string& name, bool isDirectory, int64_t size, int year, int month, int day, int hour,
                        int minute) {
    static const char* kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const char* mon = kMonths[(month >= 1 && month <= 12) ? month - 1 : 0];
    (void)year;
    // The size goes through std::to_string: the Vita's newlib printf does not take %lld.
    char when[32];
    std::snprintf(when, sizeof(when), " %s %02d %02d:%02d ", mon, day, hour, minute);
    return std::string(isDirectory ? "drwxrwxrwx" : "-rw-rw-rw-") + " 1 vita vita " + std::to_string(size < 0 ? 0 : size) + when +
           name + "\r\n";
}

bool parseFtpPortArgument(const std::string& arg, uint32_t& ip, uint16_t& port) {
    int v[6];
    char extra;
    if (std::sscanf(arg.c_str(), "%d,%d,%d,%d,%d,%d%c", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &extra) != 6) return false;
    for (int x : v)
        if (x < 0 || x > 255) return false;
    ip = (static_cast<uint32_t>(v[0]) << 24) | (static_cast<uint32_t>(v[1]) << 16) | (static_cast<uint32_t>(v[2]) << 8) |
         static_cast<uint32_t>(v[3]);
    port = static_cast<uint16_t>((v[4] << 8) | v[5]);
    return port != 0;
}

std::string ftpPasvReply(uint32_t ip, uint16_t port) {
    char buf[80];
    std::snprintf(buf, sizeof(buf), "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u)\r\n", (ip >> 24) & 255, (ip >> 16) & 255,
                  (ip >> 8) & 255, ip & 255, (port >> 8) & 255, port & 255);
    return buf;
}

} // namespace odv::net
