#pragma once
// IFileSystem on the host (std::filesystem), for tests and desktop tools.
// "ux0:" paths are mapped under a root directory, so the Vita layout in
// odv::paths works unchanged ("ux0:data/osudroid/Songs/" -> "<root>/ux0/data/osudroid/Songs/").

#include <string>

#include "odv/platform/IFileSystem.h"

namespace odv {

class HostFileSystem final : public IFileSystem {
public:
    explicit HostFileSystem(std::string root) : root_(std::move(root)) {}

    std::string resolve(const char* path) const;

    Status ensureLayout() override;
    std::unique_ptr<IReadStream> openRead(const char* path) override;
    std::unique_ptr<IWriteStream> openWrite(const char* path, bool truncate = true) override;
    bool exists(const char* path) override;
    Status makeDirs(const char* path) override;
    Status remove(const char* path) override;
    Status rename(const char* from, const char* to) override;
    Status listDir(const char* path, bool (*cb)(const DirEntry&, void*), void* user) override;
    int64_t freeSpaceBytes(const char* device = "ux0:") override;

private:
    std::string root_;
};

} // namespace odv
