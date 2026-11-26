#pragma once
// Self-contained DEFLATE (RFC 1951) and single-entry ZIP support for .odr
// replays, which are a ZIP holding one "data" entry
// (java.util.zip.ZipOutputStream / ZipInputStream).
//
// Kept dependency-free so the host tests and the Vita build share one code
// path. The compressor uses LZ77 with fixed Huffman codes: valid DEFLATE that
// any inflater (Java's included) reads, somewhat larger than zlib's dynamic
// blocks. The decompressor handles all block types.

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace odv::zip {

struct ZipError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

uint32_t crc32(const uint8_t* data, size_t size, uint32_t crc = 0);

// Raw DEFLATE streams (no zlib/gzip header).
std::vector<uint8_t> deflate(const std::vector<uint8_t>& data);
// Inflates from `data`; `consumed` (optional) receives the compressed length.
std::vector<uint8_t> inflate(const uint8_t* data, size_t size, size_t* consumed = nullptr);

struct Entry {
    std::string name;
    std::vector<uint8_t> data;
};

// The first entry of a ZIP file, read sequentially from its local header as
// ZipInputStream.getNextEntry does (stored or deflated; CRC checked when the
// header carries it).
Entry readFirstEntry(const std::vector<uint8_t>& zipFile);

// A ZIP file holding one deflated entry. `dosTime`/`dosDate` are the MS-DOS
// modification time and date fields (0x0000/0x0021 = 1980-01-01 00:00).
std::vector<uint8_t> writeSingleEntry(const std::string& name, const std::vector<uint8_t>& data, uint16_t dosTime = 0,
                                      uint16_t dosDate = 0x21);

} // namespace odv::zip
