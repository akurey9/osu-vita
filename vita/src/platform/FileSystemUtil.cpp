// Whole-file helpers shared by every IFileSystem backend.

#include <algorithm>

#include "odv/platform/IFileSystem.h"

namespace odv {

std::optional<std::vector<uint8_t>> readWholeFile(IFileSystem& fsys, const char* path) {
    auto in = fsys.openRead(path);
    if (!in) return std::nullopt;
    std::vector<uint8_t> data(static_cast<size_t>(std::max<int64_t>(0, in->size())));
    size_t got = 0;
    while (got < data.size()) {
        const int64_t n = in->read(data.data() + got, data.size() - got);
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }
    if (got != data.size()) return std::nullopt;
    return data;
}

Status writeWholeFile(IFileSystem& fsys, const char* path, const std::vector<uint8_t>& data) {
    auto out = fsys.openWrite(path, true);
    if (!out) return Status::IoError;
    if (out->write(data.data(), data.size()) != static_cast<int64_t>(data.size())) return Status::IoError;
    return out->flush();
}

} // namespace odv
