#include "utils/Zip.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace odv::zip {

// ---------------------------------------------------------------------------
// CRC-32 (IEEE 802.3, as java.util.zip.CRC32)
// ---------------------------------------------------------------------------

namespace {

const std::array<uint32_t, 256>& crcTable() {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    return table;
}

// RFC 1951 length and distance tables.
const uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                  31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

} // namespace

uint32_t crc32(const uint8_t* data, size_t size, uint32_t crc) {
    const auto& t = crcTable();
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) crc = t[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

// ---------------------------------------------------------------------------
// Inflate (structure follows zlib's "puff" reference decoder)
// ---------------------------------------------------------------------------

namespace {

constexpr int kMaxBits = 15;

struct Huffman {
    uint16_t count[kMaxBits + 1];
    uint16_t symbol[288];
};

class Inflater {
public:
    Inflater(const uint8_t* in, size_t size) : in_(in), size_(size) {}

    std::vector<uint8_t> run(size_t* consumed) {
        int last;
        do {
            last = bits(1);
            const int type = bits(2);
            if (type == 0) stored();
            else if (type == 1) fixed();
            else if (type == 2) dynamic();
            else throw ZipError("invalid deflate block type");
        } while (!last);
        if (consumed) *consumed = pos_;
        return std::move(out_);
    }

private:
    const uint8_t* in_;
    size_t size_;
    size_t pos_ = 0;
    uint32_t bitbuf_ = 0;
    int bitcnt_ = 0;
    std::vector<uint8_t> out_;

    int bits(int need) {
        uint32_t val = bitbuf_;
        while (bitcnt_ < need) {
            if (pos_ >= size_) throw ZipError("unexpected end of deflate data");
            val |= static_cast<uint32_t>(in_[pos_++]) << bitcnt_;
            bitcnt_ += 8;
        }
        bitbuf_ = val >> need;
        bitcnt_ -= need;
        return static_cast<int>(val & ((1u << need) - 1));
    }

    void stored() {
        bitbuf_ = 0;
        bitcnt_ = 0;
        if (pos_ + 4 > size_) throw ZipError("unexpected end of stored block");
        const unsigned len = in_[pos_] | (in_[pos_ + 1] << 8);
        const unsigned nlen = in_[pos_ + 2] | (in_[pos_ + 3] << 8);
        pos_ += 4;
        if (len != (~nlen & 0xFFFF)) throw ZipError("stored block length mismatch");
        if (pos_ + len > size_) throw ZipError("unexpected end of stored block");
        out_.insert(out_.end(), in_ + pos_, in_ + pos_ + len);
        pos_ += len;
    }

    // Returns 0 for a complete code, > 0 for an incomplete one; throws if over-subscribed.
    static int construct(Huffman& h, const uint16_t* length, int n) {
        std::memset(h.count, 0, sizeof(h.count));
        for (int s = 0; s < n; ++s) h.count[length[s]]++;
        if (h.count[0] == n) return 0;

        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= h.count[len];
            if (left < 0) throw ZipError("over-subscribed Huffman code");
        }

        uint16_t offs[kMaxBits + 1];
        offs[1] = 0;
        for (int len = 1; len < kMaxBits; ++len) offs[len + 1] = offs[len] + h.count[len];
        for (int s = 0; s < n; ++s)
            if (length[s] != 0) h.symbol[offs[length[s]]++] = static_cast<uint16_t>(s);
        return left;
    }

    int decode(const Huffman& h) {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            code |= bits(1);
            const int count = h.count[len];
            if (code - count < first) return h.symbol[index + (code - first)];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        throw ZipError("invalid Huffman code");
    }

    void codes(const Huffman& lencode, const Huffman& distcode) {
        for (;;) {
            int symbol = decode(lencode);
            if (symbol < 256) {
                out_.push_back(static_cast<uint8_t>(symbol));
            } else if (symbol == 256) {
                return;
            } else {
                symbol -= 257;
                if (symbol >= 29) throw ZipError("invalid length symbol");
                const int len = kLengthBase[symbol] + bits(kLengthExtra[symbol]);
                const int dsym = decode(distcode);
                if (dsym >= 30) throw ZipError("invalid distance symbol");
                const size_t dist = static_cast<size_t>(kDistBase[dsym] + bits(kDistExtra[dsym]));
                if (dist > out_.size()) throw ZipError("distance too far back");
                const size_t from = out_.size() - dist;
                for (int i = 0; i < len; ++i) out_.push_back(out_[from + i]);
            }
        }
    }

    void fixed() {
        struct Tables {
            Huffman lencode, distcode;
        };
        // Function-local static: built once, thread-safe.
        static const Tables tables = [] {
            Tables t;
            uint16_t lengths[288];
            int s = 0;
            for (; s < 144; ++s) lengths[s] = 8;
            for (; s < 256; ++s) lengths[s] = 9;
            for (; s < 280; ++s) lengths[s] = 7;
            for (; s < 288; ++s) lengths[s] = 8;
            construct(t.lencode, lengths, 288);
            for (s = 0; s < 30; ++s) lengths[s] = 5;
            construct(t.distcode, lengths, 30);
            return t;
        }();
        codes(tables.lencode, tables.distcode);
    }

    void dynamic() {
        static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        uint16_t lengths[320];
        Huffman lencode, distcode;

        const int nlen = bits(5) + 257;
        const int ndist = bits(5) + 1;
        const int ncode = bits(4) + 4;
        if (nlen > 286 || ndist > 30) throw ZipError("bad dynamic block counts");

        int index = 0;
        for (; index < ncode; ++index) lengths[order[index]] = static_cast<uint16_t>(bits(3));
        for (; index < 19; ++index) lengths[order[index]] = 0;
        if (construct(lencode, lengths, 19) != 0) throw ZipError("incomplete code-length code");

        index = 0;
        while (index < nlen + ndist) {
            int symbol = decode(lencode);
            if (symbol < 16) {
                lengths[index++] = static_cast<uint16_t>(symbol);
                continue;
            }
            uint16_t len = 0;
            if (symbol == 16) {
                if (index == 0) throw ZipError("repeat with no previous length");
                len = lengths[index - 1];
                symbol = 3 + bits(2);
            } else if (symbol == 17) {
                symbol = 3 + bits(3);
            } else {
                symbol = 11 + bits(7);
            }
            if (index + symbol > nlen + ndist) throw ZipError("too many code lengths");
            while (symbol--) lengths[index++] = len;
        }
        if (lengths[256] == 0) throw ZipError("no end-of-block code");

        int err = construct(lencode, lengths, nlen);
        if (err > 0 && nlen - lencode.count[0] != 1) throw ZipError("incomplete literal/length code");
        err = construct(distcode, lengths + nlen, ndist);
        if (err > 0 && ndist - distcode.count[0] != 1) throw ZipError("incomplete distance code");

        codes(lencode, distcode);
    }
};

// ---------------------------------------------------------------------------
// Deflate: greedy LZ77 + fixed Huffman codes
// ---------------------------------------------------------------------------

class BitWriter {
public:
    void put(uint32_t value, int nbits) {
        buf_ |= static_cast<uint64_t>(value) << cnt_;
        cnt_ += nbits;
        while (cnt_ >= 8) {
            out.push_back(static_cast<uint8_t>(buf_));
            buf_ >>= 8;
            cnt_ -= 8;
        }
    }

    // Huffman codes are defined MSB-first but packed starting at the LSB.
    void putCode(uint32_t code, int len) {
        uint32_t rev = 0;
        for (int i = 0; i < len; ++i) rev |= ((code >> i) & 1u) << (len - 1 - i);
        put(rev, len);
    }

    void flush() {
        if (cnt_ > 0) out.push_back(static_cast<uint8_t>(buf_));
        buf_ = 0;
        cnt_ = 0;
    }

    std::vector<uint8_t> out;

private:
    uint64_t buf_ = 0;
    int cnt_ = 0;
};

void putLiteral(BitWriter& w, int v) {
    if (v < 144) w.putCode(0x30 + v, 8);
    else if (v < 256) w.putCode(0x190 + (v - 144), 9);
    else if (v < 280) w.putCode(v - 256, 7);
    else w.putCode(0xC0 + (v - 280), 8);
}

void putMatch(BitWriter& w, int len, int dist) {
    int li = 28;
    while (kLengthBase[li] > len) --li;
    putLiteral(w, 257 + li);
    if (kLengthExtra[li]) w.put(static_cast<uint32_t>(len - kLengthBase[li]), kLengthExtra[li]);

    int di = 29;
    while (kDistBase[di] > dist) --di;
    w.putCode(static_cast<uint32_t>(di), 5);
    if (kDistExtra[di]) w.put(static_cast<uint32_t>(dist - kDistBase[di]), kDistExtra[di]);
}

} // namespace

std::vector<uint8_t> inflate(const uint8_t* data, size_t size, size_t* consumed) {
    return Inflater(data, size).run(consumed);
}

std::vector<uint8_t> deflate(const std::vector<uint8_t>& data) {
    constexpr int kWindow = 32768;
    constexpr int kMask = kWindow - 1;
    constexpr int kHashSize = 1 << 15;
    constexpr int kMinMatch = 3;
    constexpr int kMaxMatch = 258;
    constexpr int kMaxChain = 128;

    BitWriter w;
    w.put(1, 1);  // BFINAL
    w.put(1, 2);  // BTYPE = 01 (fixed Huffman)

    const int n = static_cast<int>(data.size());
    std::vector<int> head(kHashSize, -1);
    std::vector<int> prev(kWindow, -1);
    auto hashAt = [&](int i) {
        return ((data[i] << 10) ^ (data[i + 1] << 5) ^ data[i + 2]) & (kHashSize - 1);
    };
    auto insert = [&](int i) {
        const int h = hashAt(i);
        prev[i & kMask] = head[h];
        head[h] = i;
    };

    int i = 0;
    while (i < n) {
        int bestLen = 0, bestDist = 0;
        if (i + kMinMatch <= n) {
            const int maxLen = std::min(kMaxMatch, n - i);
            int cand = head[hashAt(i)];
            for (int chain = 0; cand >= 0 && i - cand <= kWindow && chain < kMaxChain; ++chain) {
                int len = 0;
                while (len < maxLen && data[cand + len] == data[i + len]) ++len;
                if (len > bestLen) {
                    bestLen = len;
                    bestDist = i - cand;
                    if (len == maxLen) break;
                }
                const int next = prev[cand & kMask];
                if (next >= cand) break;  // slot reused by a newer position
                cand = next;
            }
            insert(i);
        }

        if (bestLen >= kMinMatch) {
            putMatch(w, bestLen, bestDist);
            for (int k = 1; k < bestLen; ++k)
                if (i + k + kMinMatch <= n) insert(i + k);
            i += bestLen;
        } else {
            putLiteral(w, data[i]);
            ++i;
        }
    }

    putLiteral(w, 256);
    w.flush();
    return std::move(w.out);
}

// ---------------------------------------------------------------------------
// ZIP container
// ---------------------------------------------------------------------------

namespace {

uint16_t le16(const std::vector<uint8_t>& b, size_t at) {
    if (at + 2 > b.size()) throw ZipError("truncated ZIP header");
    return static_cast<uint16_t>(b[at] | (b[at + 1] << 8));
}

uint32_t le32(const std::vector<uint8_t>& b, size_t at) {
    if (at + 4 > b.size()) throw ZipError("truncated ZIP header");
    return static_cast<uint32_t>(b[at]) | (static_cast<uint32_t>(b[at + 1]) << 8) |
           (static_cast<uint32_t>(b[at + 2]) << 16) | (static_cast<uint32_t>(b[at + 3]) << 24);
}

void put16(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
}

void put32(std::vector<uint8_t>& b, uint32_t v) {
    put16(b, v & 0xFFFF);
    put16(b, v >> 16);
}

} // namespace

Entry readFirstEntry(const std::vector<uint8_t>& zipFile) {
    if (le32(zipFile, 0) != 0x04034b50) throw ZipError("not a ZIP file");
    const uint16_t flags = le16(zipFile, 6);
    const uint16_t method = le16(zipFile, 8);
    const uint32_t crc = le32(zipFile, 14);
    const uint32_t csize = le32(zipFile, 18);
    const uint32_t usize = le32(zipFile, 22);
    const uint16_t nameLen = le16(zipFile, 26);
    const uint16_t extraLen = le16(zipFile, 28);
    const size_t dataStart = 30 + static_cast<size_t>(nameLen) + extraLen;
    if (dataStart > zipFile.size()) throw ZipError("truncated ZIP header");
    if (flags & 1) throw ZipError("encrypted ZIP entries are not supported");

    Entry e;
    e.name.assign(reinterpret_cast<const char*>(zipFile.data() + 30), nameLen);
    const bool sizesKnown = (flags & 8) == 0;

    if (method == 0) {
        if (!sizesKnown) throw ZipError("stored entry without sizes");
        if (dataStart + csize > zipFile.size()) throw ZipError("truncated ZIP entry");
        e.data.assign(zipFile.begin() + dataStart, zipFile.begin() + dataStart + csize);
    } else if (method == 8) {
        e.data = inflate(zipFile.data() + dataStart, zipFile.size() - dataStart);
    } else {
        throw ZipError("unsupported ZIP compression method " + std::to_string(method));
    }

    if (sizesKnown && (e.data.size() != usize || crc32(e.data.data(), e.data.size()) != crc)) {
        throw ZipError("ZIP entry is corrupted (size or CRC mismatch)");
    }
    return e;
}

std::vector<uint8_t> writeSingleEntry(const std::string& name, const std::vector<uint8_t>& data, uint16_t dosTime,
                                      uint16_t dosDate) {
    const std::vector<uint8_t> compressed = deflate(data);
    const uint32_t crc = crc32(data.data(), data.size());

    std::vector<uint8_t> z;
    z.reserve(compressed.size() + 2 * name.size() + 100);

    // Local file header
    put32(z, 0x04034b50);
    put16(z, 20);  // version needed
    put16(z, 0);   // flags
    put16(z, 8);   // deflated
    put16(z, dosTime);
    put16(z, dosDate);
    put32(z, crc);
    put32(z, static_cast<uint32_t>(compressed.size()));
    put32(z, static_cast<uint32_t>(data.size()));
    put16(z, static_cast<uint32_t>(name.size()));
    put16(z, 0);
    z.insert(z.end(), name.begin(), name.end());
    z.insert(z.end(), compressed.begin(), compressed.end());

    // Central directory
    const uint32_t cdOffset = static_cast<uint32_t>(z.size());
    put32(z, 0x02014b50);
    put16(z, 20);  // version made by
    put16(z, 20);  // version needed
    put16(z, 0);
    put16(z, 8);
    put16(z, dosTime);
    put16(z, dosDate);
    put32(z, crc);
    put32(z, static_cast<uint32_t>(compressed.size()));
    put32(z, static_cast<uint32_t>(data.size()));
    put16(z, static_cast<uint32_t>(name.size()));
    put16(z, 0);  // extra
    put16(z, 0);  // comment
    put16(z, 0);  // disk
    put16(z, 0);  // internal attributes
    put32(z, 0);  // external attributes
    put32(z, 0);  // local header offset
    z.insert(z.end(), name.begin(), name.end());
    const uint32_t cdSize = static_cast<uint32_t>(z.size()) - cdOffset;

    // End of central directory
    put32(z, 0x06054b50);
    put16(z, 0);
    put16(z, 0);
    put16(z, 1);
    put16(z, 1);
    put32(z, cdSize);
    put32(z, cdOffset);
    put16(z, 0);
    return z;
}

} // namespace odv::zip
