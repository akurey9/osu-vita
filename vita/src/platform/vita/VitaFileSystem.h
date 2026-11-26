#pragma once
// sceIo backend for IFileSystem. Vita-only.

#include "odv/platform/IFileSystem.h"

namespace odv {

class VitaFileSystem final : public IFileSystem {
public:
    Status ensureLayout() override;
    std::unique_ptr<IReadStream> openRead(const char* path) override;
    std::unique_ptr<IWriteStream> openWrite(const char* path, bool truncate = true) override;
    bool exists(const char* path) override;
    Status makeDirs(const char* path) override;
    Status remove(const char* path) override;
    Status rename(const char* from, const char* to) override;
    Status listDir(const char* path, bool (*cb)(const DirEntry&, void*), void* user) override;
    int64_t freeSpaceBytes(const char* device = "ux0:") override;
};

} // namespace odv
