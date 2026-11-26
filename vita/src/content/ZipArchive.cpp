#include "content/ZipArchive.h"

#include <algorithm>

namespace odv::content {

namespace {

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t le64(const uint8_t* p) { return static_cast<uint64_t>(le32(p)) | (static_cast<uint64_t>(le32(p + 4)) << 32); }

constexpr uint32_t kEndOfCentralDirectory = 0x06054b50;
constexpr uint32_t kZip64EndLocator = 0x07064b50;
constexpr uint32_t kZip64End = 0x06064b50;
constexpr uint32_t kCentralHeader = 0x02014b50;
constexpr uint32_t kLocalHeader = 0x04034b50;

} // namespace

void ZipArchive::readAt(uint64_t offset, void* dst, size_t n) {
    if (offset + n > static_cast<uint64_t>(size_) || !in_.seek(static_cast<int64_t>(offset)))
        throw zip::ZipError("zip: read past the end of the file");
    auto* out = static_cast<uint8_t*>(dst);
    size_t done = 0;
    while (done < n) {
        const int64_t got = in_.read(out + done, n - done);
        if (got <= 0) throw zip::ZipError("zip: short read");
        done += static_cast<size_t>(got);
    }
}

ZipArchive::ZipArchive(IReadStream& in) : in_(in), size_(in.size()) {
    if (size_ < 22) throw zip::ZipError("zip: file too small");

    // The end-of-central-directory record sits in the last 22 + 65535 (comment) bytes.
    const uint64_t tailSize = static_cast<uint64_t>(std::min<int64_t>(size_, 22 + 65535));
    std::vector<uint8_t> tail(static_cast<size_t>(tailSize));
    readAt(static_cast<uint64_t>(size_) - tailSize, tail.data(), tail.size());
    int64_t eocd = -1;
    for (int64_t i = static_cast<int64_t>(tail.size()) - 22; i >= 0; --i)
        if (le32(&tail[static_cast<size_t>(i)]) == kEndOfCentralDirectory) {
            eocd = i;
            break;
        }
    if (eocd < 0) throw zip::ZipError("zip: no end of central directory");
    const uint8_t* e = &tail[static_cast<size_t>(eocd)];
    uint64_t count = le16(e + 10);
    uint64_t cdSize = le32(e + 12);
    uint64_t cdOffset = le32(e + 16);

    // ZIP64: the locator precedes the EOCD record.
    const uint64_t eocdOffset = static_cast<uint64_t>(size_) - tailSize + static_cast<uint64_t>(eocd);
    if ((count == 0xFFFF || cdSize == 0xFFFFFFFF || cdOffset == 0xFFFFFFFF) && eocdOffset >= 20) {
        uint8_t locator[20];
        readAt(eocdOffset - 20, locator, sizeof locator);
        if (le32(locator) == kZip64EndLocator) {
            uint8_t z[56];
            readAt(le64(locator + 8), z, sizeof z);
            if (le32(z) != kZip64End) throw zip::ZipError("zip: bad ZIP64 record");
            count = le64(z + 32);
            cdSize = le64(z + 40);
            cdOffset = le64(z + 48);
        }
    }
    if (cdOffset + cdSize > static_cast<uint64_t>(size_)) throw zip::ZipError("zip: central directory out of range");

    std::vector<uint8_t> cd(static_cast<size_t>(cdSize));
    if (!cd.empty()) readAt(cdOffset, cd.data(), cd.size());
    size_t p = 0;
    for (uint64_t i = 0; i < count; ++i) {
        if (p + 46 > cd.size() || le32(&cd[p]) != kCentralHeader) throw zip::ZipError("zip: bad central directory entry");
        const uint8_t* h = &cd[p];
        ZipEntryInfo info;
        info.flags = le16(h + 8);
        info.method = le16(h + 10);
        info.crc = le32(h + 16);
        info.compressedSize = le32(h + 20);
        info.size = le32(h + 24);
        const uint16_t nameLen = le16(h + 28), extraLen = le16(h + 30), commentLen = le16(h + 32);
        info.localHeaderOffset = le32(h + 42);
        if (p + 46 + nameLen + extraLen + commentLen > cd.size()) throw zip::ZipError("zip: truncated central directory");
        info.name.assign(reinterpret_cast<const char*>(h + 46), nameLen);
        // ZIP64 extra field (0x0001): the values that were 0xFFFFFFFF, in order.
        const uint8_t* x = h + 46 + nameLen;
        for (size_t q = 0; q + 4 <= extraLen;) {
            const uint16_t id = le16(x + q), len = le16(x + q + 2);
            if (id == 0x0001) {
                size_t r = q + 4;
                if (info.size == 0xFFFFFFFF && r + 8 <= q + 4 + len) info.size = le64(x + r), r += 8;
                if (info.compressedSize == 0xFFFFFFFF && r + 8 <= q + 4 + len) info.compressedSize = le64(x + r), r += 8;
                if (info.localHeaderOffset == 0xFFFFFFFF && r + 8 <= q + 4 + len) info.localHeaderOffset = le64(x + r);
            }
            q += 4u + len;
        }
        entries_.push_back(std::move(info));
        p += 46u + nameLen + extraLen + commentLen;
    }
}

std::vector<uint8_t> ZipArchive::read(const ZipEntryInfo& entry) {
    if (entry.flags & 1) throw zip::ZipError("zip: encrypted entry");
    uint8_t lh[30];
    readAt(entry.localHeaderOffset, lh, sizeof lh);
    if (le32(lh) != kLocalHeader) throw zip::ZipError("zip: bad local header");
    const uint64_t dataOffset = entry.localHeaderOffset + 30 + le16(lh + 26) + le16(lh + 28);
    std::vector<uint8_t> compressed(static_cast<size_t>(entry.compressedSize));
    if (!compressed.empty()) readAt(dataOffset, compressed.data(), compressed.size());

    std::vector<uint8_t> data;
    if (entry.method == 0) data = std::move(compressed);
    else if (entry.method == 8) data = compressed.empty() ? std::vector<uint8_t>{} : zip::inflate(compressed.data(), compressed.size());
    else throw zip::ZipError("zip: unsupported compression method " + std::to_string(entry.method));
    if (data.size() != entry.size) throw zip::ZipError("zip: size mismatch in " + entry.name);
    if (zip::crc32(data.data(), data.size()) != entry.crc) throw zip::ZipError("zip: CRC mismatch in " + entry.name);
    return data;
}

std::string safeEntryPath(const std::string& name) {
    std::string path = name;
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.empty() || path[0] == '/' || path.find(':') != std::string::npos) return {};
    // Reject any ".." component.
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        if (end == std::string::npos) end = path.size();
        if (path.compare(start, end - start, "..") == 0) return {};
        start = end + 1;
    }
    return path;
}

} // namespace odv::content
