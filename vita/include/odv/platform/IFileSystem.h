#pragma once
#include <memory>
#include <optional>
#include <vector>

#include "odv/core/Types.h"

namespace odv {

// Root layout on the memory card.
namespace paths {
constexpr const char* kRoot     = "ux0:data/osudroid/";
constexpr const char* kSongs    = "ux0:data/osudroid/Songs/";
constexpr const char* kSkins    = "ux0:data/osudroid/Skins/";
constexpr const char* kReplays  = "ux0:data/osudroid/Replays/";   // .odr, byte-compatible with Android
constexpr const char* kCache    = "ux0:data/osudroid/cache/";
constexpr const char* kImport   = "ux0:data/osudroid/import/";    // drop .osz/.osk here
constexpr const char* kDatabase = "ux0:data/osudroid/osudroid.db";  // unused: the Vita stores JSON (below)
constexpr const char* kLibrary  = "ux0:data/osudroid/library.json";  // BeatmapInfo rows
constexpr const char* kScores   = "ux0:data/osudroid/scores.json";   // ScoreInfo rows
constexpr const char* kConfig   = "ux0:data/osudroid/config.ini";
} // namespace paths

class IReadStream {
public:
    virtual ~IReadStream() = default;
    virtual int64_t read(void* dst, size_t bytes) = 0;    // <0 on error, 0 on EOF
    virtual bool    seek(int64_t offset) = 0;
    virtual int64_t size() const = 0;
};

class IWriteStream {
public:
    virtual ~IWriteStream() = default;
    virtual int64_t write(const void* src, size_t bytes) = 0;
    virtual Status  flush() = 0;
};

struct DirEntry { char name[256]; bool isDir; int64_t size; };

class IFileSystem {
public:
    virtual ~IFileSystem() = default;
    virtual Status ensureLayout() = 0;    // mkdir -p every paths::*
    virtual std::unique_ptr<IReadStream>  openRead(const char* path) = 0;   // nullptr if missing
    virtual std::unique_ptr<IWriteStream> openWrite(const char* path, bool truncate = true) = 0;
    virtual bool   exists(const char* path) = 0;
    virtual Status makeDirs(const char* path) = 0;
    virtual Status remove(const char* path) = 0;
    virtual Status rename(const char* from, const char* to) = 0;  // atomic finish of downloads
    // Iterate a directory without allocating a full listing.
    virtual Status listDir(const char* path, bool (*cb)(const DirEntry&, void*), void* user) = 0;
    virtual int64_t freeSpaceBytes(const char* device = "ux0:") = 0;
};

// Whole-file helpers on top of any IFileSystem.
std::optional<std::vector<uint8_t>> readWholeFile(IFileSystem& fs, const char* path);
Status writeWholeFile(IFileSystem& fs, const char* path, const std::vector<uint8_t>& data);

} // namespace odv
