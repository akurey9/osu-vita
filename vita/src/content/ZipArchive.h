#pragma once
// Random-access ZIP reading for .osz/.osk imports (what zip4j's ZipFile does
// for FileUtils.extractZip): the central directory is parsed from the end of
// the file, then entries are read one at a time (stored or deflated, CRC
// checked), so peak memory is one entry. ZIP64 sizes/offsets are supported;
// encrypted entries are not (zip4j would ask for a password).

#include <cstdint>
#include <string>
#include <vector>

#include "odv/platform/IFileSystem.h"
#include "utils/Zip.h"

namespace odv::content {

struct ZipEntryInfo {
    std::string name;          // as stored (UTF-8 when general-purpose bit 11 is set; raw bytes otherwise)
    uint16_t flags = 0;
    uint16_t method = 0;       // 0 stored, 8 deflated
    uint32_t crc = 0;
    uint64_t compressedSize = 0;
    uint64_t size = 0;
    uint64_t localHeaderOffset = 0;
    bool isDirectory() const { return !name.empty() && (name.back() == '/' || name.back() == '\\'); }
};

class ZipArchive {
public:
    // Parses the central directory. Throws zip::ZipError when the file is not a valid ZIP.
    explicit ZipArchive(IReadStream& in);

    const std::vector<ZipEntryInfo>& entries() const { return entries_; }
    // Decompresses one entry (CRC checked). Throws zip::ZipError.
    std::vector<uint8_t> read(const ZipEntryInfo& entry);

private:
    IReadStream& in_;
    int64_t size_ = 0;
    std::vector<ZipEntryInfo> entries_;

    void readAt(uint64_t offset, void* dst, size_t n);
};

// An entry name that is safe to extract under a folder: relative, no "..", no
// drive letters; backslashes become slashes. Empty when unsafe.
std::string safeEntryPath(const std::string& name);

} // namespace odv::content
