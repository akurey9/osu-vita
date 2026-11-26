#pragma once
// The platform-free parts of osu!vita's FTP server (used to drop profile pictures into the game by
// drag and drop from a PC's file manager or an FTP client): command parsing, path resolution sandboxed
// to the shared folder, and reply formatting.

#include <cstdint>
#include <optional>
#include <string>

namespace odv::net {

struct FtpCommand {
    std::string verb;  // upper case ("STOR")
    std::string arg;   // the rest of the line, CR/LF removed
};
FtpCommand parseFtpCommand(const std::string& line);

// The virtual absolute path ("/", "/a", "/a/b") of `arg` taken from directory `cwd`; ".." never climbs
// above "/", so every result stays inside the shared folder.
std::string ftpResolve(const std::string& cwd, const std::string& arg);
// The real path: `root` (ending in '/') joined with a virtual path ("/" gives root without the slash).
std::string ftpRealPath(const std::string& root, const std::string& virtualPath);

// A Unix "ls -l" line for LIST (with CRLF).
std::string ftpListLine(const std::string& name, bool isDirectory, int64_t size, int year, int month, int day, int hour,
                        int minute);

// "h1,h2,h3,h4,p1,p2" (PORT): the address in host order and the port.
bool parseFtpPortArgument(const std::string& arg, uint32_t& ip, uint16_t& port);
// "227 Entering Passive Mode (h1,h2,h3,h4,p1,p2)" (with CRLF); ip in host order.
std::string ftpPasvReply(uint32_t ip, uint16_t port);

} // namespace odv::net
