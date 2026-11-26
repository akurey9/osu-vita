#include "platform/host/HostFileSystem.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;

namespace odv {

namespace {

class FileReadStream final : public IReadStream {
public:
    explicit FileReadStream(FILE* f) : f_(f) {
        std::fseek(f_, 0, SEEK_END);
        size_ = std::ftell(f_);
        std::fseek(f_, 0, SEEK_SET);
    }
    ~FileReadStream() override { std::fclose(f_); }
    int64_t read(void* dst, size_t bytes) override {
        const size_t n = std::fread(dst, 1, bytes, f_);
        return n == 0 && std::ferror(f_) ? -1 : static_cast<int64_t>(n);
    }
    bool seek(int64_t offset) override { return std::fseek(f_, static_cast<long>(offset), SEEK_SET) == 0; }
    int64_t size() const override { return size_; }

private:
    FILE* f_;
    int64_t size_ = 0;
};

class FileWriteStream final : public IWriteStream {
public:
    explicit FileWriteStream(FILE* f) : f_(f) {}
    ~FileWriteStream() override { std::fclose(f_); }
    int64_t write(const void* src, size_t bytes) override {
        return static_cast<int64_t>(std::fwrite(src, 1, bytes, f_));
    }
    Status flush() override { return std::fflush(f_) == 0 ? Status::Ok : Status::IoError; }

private:
    FILE* f_;
};

} // namespace

std::string HostFileSystem::resolve(const char* path) const {
    std::string p = path;
    const size_t colon = p.find(':');
    if (colon != std::string::npos && colon > 0 && colon < 8) {
        // "ux0:data/..." -> "<root>/ux0/data/..."
        std::string rest = p.substr(colon + 1);
        while (!rest.empty() && (rest[0] == '/' || rest[0] == '\\')) rest.erase(0, 1);
        return (fs::path(root_) / p.substr(0, colon) / rest).string();
    }
    return (fs::path(root_) / p).string();
}

Status HostFileSystem::ensureLayout() {
    for (const char* dir : {paths::kRoot, paths::kSongs, paths::kSkins, paths::kReplays, paths::kCache, paths::kImport}) {
        if (makeDirs(dir) != Status::Ok) return Status::IoError;
    }
    return Status::Ok;
}

std::unique_ptr<IReadStream> HostFileSystem::openRead(const char* path) {
    FILE* f = std::fopen(resolve(path).c_str(), "rb");
    return f ? std::make_unique<FileReadStream>(f) : nullptr;
}

std::unique_ptr<IWriteStream> HostFileSystem::openWrite(const char* path, bool truncate) {
    const std::string p = resolve(path);
    std::error_code ec;
    fs::create_directories(fs::path(p).parent_path(), ec);
    FILE* f = std::fopen(p.c_str(), truncate ? "wb" : "ab");
    return f ? std::make_unique<FileWriteStream>(f) : nullptr;
}

bool HostFileSystem::exists(const char* path) {
    std::error_code ec;
    return fs::exists(resolve(path), ec);
}

Status HostFileSystem::makeDirs(const char* path) {
    std::error_code ec;
    fs::create_directories(resolve(path), ec);
    return ec ? Status::IoError : Status::Ok;
}

Status HostFileSystem::remove(const char* path) {
    std::error_code ec;
    fs::remove_all(resolve(path), ec);
    return ec ? Status::IoError : Status::Ok;
}

Status HostFileSystem::rename(const char* from, const char* to) {
    std::error_code ec;
    fs::rename(resolve(from), resolve(to), ec);
    return ec ? Status::IoError : Status::Ok;
}

Status HostFileSystem::listDir(const char* path, bool (*cb)(const DirEntry&, void*), void* user) {
    std::error_code ec;
    fs::directory_iterator it(resolve(path), ec), end;
    if (ec) return Status::NotFound;
    for (; it != end; it.increment(ec)) {
        if (ec) return Status::IoError;
        DirEntry e{};
        const std::string name = it->path().filename().string();
        std::strncpy(e.name, name.c_str(), sizeof(e.name) - 1);
        e.isDir = it->is_directory(ec);
        e.size = e.isDir ? 0 : static_cast<int64_t>(it->file_size(ec));
        if (!cb(e, user)) break;
    }
    return Status::Ok;
}

int64_t HostFileSystem::freeSpaceBytes(const char*) {
    std::error_code ec;
    const auto info = fs::space(root_, ec);
    return ec ? -1 : static_cast<int64_t>(info.available);
}

} // namespace odv
