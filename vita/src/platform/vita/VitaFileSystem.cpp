// sceIo file system (psp2/io/fcntl.h, psp2/io/stat.h, psp2/io/dirent.h,
// psp2/appmgr.h).

#include "platform/vita/VitaFileSystem.h"

#include <psp2/appmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include <cstring>
#include <string>

namespace odv {

namespace {

class SceReadStream final : public IReadStream {
public:
    SceReadStream(SceUID fd, int64_t size) : fd_(fd), size_(size) {}
    ~SceReadStream() override { sceIoClose(fd_); }
    int64_t read(void* dst, size_t bytes) override { return sceIoRead(fd_, dst, static_cast<SceSize>(bytes)); }
    bool seek(int64_t offset) override { return sceIoLseek(fd_, offset, SCE_SEEK_SET) >= 0; }
    int64_t size() const override { return size_; }

private:
    SceUID fd_;
    int64_t size_;
};

class SceWriteStream final : public IWriteStream {
public:
    explicit SceWriteStream(SceUID fd) : fd_(fd) {}
    ~SceWriteStream() override { sceIoClose(fd_); }
    int64_t write(const void* src, size_t bytes) override { return sceIoWrite(fd_, src, static_cast<SceSize>(bytes)); }
    Status flush() override { return sceIoSyncByFd(fd_, 0) >= 0 ? Status::Ok : Status::IoError; }

private:
    SceUID fd_;
};

std::string parentOf(const std::string& p) {
    const size_t slash = p.find_last_of('/');
    return slash == std::string::npos ? std::string() : p.substr(0, slash);
}

} // namespace

Status VitaFileSystem::ensureLayout() {
    for (const char* dir : {paths::kRoot, paths::kSongs, paths::kSkins, paths::kReplays, paths::kCache, paths::kImport}) {
        if (makeDirs(dir) != Status::Ok) return Status::IoError;
    }
    return Status::Ok;
}

std::unique_ptr<IReadStream> VitaFileSystem::openRead(const char* path) {
    SceIoStat st{};
    if (sceIoGetstat(path, &st) < 0 || SCE_S_ISDIR(st.st_mode)) return nullptr;
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return nullptr;
    return std::make_unique<SceReadStream>(fd, static_cast<int64_t>(st.st_size));
}

std::unique_ptr<IWriteStream> VitaFileSystem::openWrite(const char* path, bool truncate) {
    const std::string parent = parentOf(path);
    if (!parent.empty()) makeDirs(parent.c_str());
    const int flags = SCE_O_WRONLY | SCE_O_CREAT | (truncate ? SCE_O_TRUNC : SCE_O_APPEND);
    const SceUID fd = sceIoOpen(path, flags, 0777);
    if (fd < 0) return nullptr;
    return std::make_unique<SceWriteStream>(fd);
}

bool VitaFileSystem::exists(const char* path) {
    SceIoStat st{};
    return sceIoGetstat(path, &st) >= 0;
}

Status VitaFileSystem::makeDirs(const char* path) {
    // mkdir -p: create each component after the device prefix ("ux0:").
    std::string p = path;
    while (!p.empty() && p.back() == '/') p.pop_back();
    const size_t colon = p.find(':');
    size_t pos = colon == std::string::npos ? 0 : colon + 1;
    while (pos <= p.size()) {
        const size_t next = p.find('/', pos + 1);
        const std::string partial = p.substr(0, next == std::string::npos ? p.size() : next);
        if (partial.size() > colon + 1 && !exists(partial.c_str())) {
            if (sceIoMkdir(partial.c_str(), 0777) < 0 && !exists(partial.c_str())) return Status::IoError;
        }
        if (next == std::string::npos) break;
        pos = next;
    }
    return Status::Ok;
}

Status VitaFileSystem::remove(const char* path) {
    SceIoStat st{};
    if (sceIoGetstat(path, &st) < 0) return Status::NotFound;
    if (!SCE_S_ISDIR(st.st_mode)) return sceIoRemove(path) >= 0 ? Status::Ok : Status::IoError;

    // Recursive delete for directories.
    struct Ctx {
        VitaFileSystem* self;
        std::string base;
        Status status = Status::Ok;
    } ctx{this, std::string(path)};
    listDir(path, [](const DirEntry& e, void* u) {
        auto* c = static_cast<Ctx*>(u);
        const std::string child = c->base + (c->base.back() == '/' ? "" : "/") + e.name;
        if (c->self->remove(child.c_str()) != Status::Ok) c->status = Status::IoError;
        return true;
    }, &ctx);
    if (ctx.status != Status::Ok) return ctx.status;
    return sceIoRmdir(path) >= 0 ? Status::Ok : Status::IoError;
}

Status VitaFileSystem::rename(const char* from, const char* to) {
    return sceIoRename(from, to) >= 0 ? Status::Ok : Status::IoError;
}

Status VitaFileSystem::listDir(const char* path, bool (*cb)(const DirEntry&, void*), void* user) {
    const SceUID dir = sceIoDopen(path);
    if (dir < 0) return Status::NotFound;
    SceIoDirent d{};
    while (sceIoDread(dir, &d) > 0) {
        DirEntry e{};
        const size_t len = strnlen(d.d_name, sizeof(e.name) - 1);  // e.name is zero-filled: always terminated
        std::memcpy(e.name, d.d_name, len);
        e.isDir = SCE_S_ISDIR(d.d_stat.st_mode);
        e.size = e.isDir ? 0 : static_cast<int64_t>(d.d_stat.st_size);
        if (!cb(e, user)) break;
        std::memset(&d, 0, sizeof(d));
    }
    sceIoDclose(dir);
    return Status::Ok;
}

int64_t VitaFileSystem::freeSpaceBytes(const char* device) {
    uint64_t max = 0, free = 0;
    if (sceAppMgrGetDevInfo(device, &max, &free) < 0) return -1;
    return static_cast<int64_t>(free);
}

} // namespace odv
