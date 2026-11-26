#pragma once
// Minimal streaming MD5 (RFC 1321). Beatmap MD5s identify maps for
// leaderboards, replays and the local database, so they must match Android.

#include <cstddef>
#include <cstdint>
#include <string>

namespace odv {

class Md5 {
public:
    Md5();
    void update(const void* data, size_t len);
    std::string hexDigest();  // finalizes; lowercase hex like Android's FileUtils

    // Returns an empty string if the file cannot be read.
    static std::string ofFile(const std::string& path);

private:
    uint32_t state_[4];
    uint64_t bitCount_ = 0;
    uint8_t buffer_[64];
    size_t bufferLen_ = 0;
    bool finalized_ = false;

    void transform(const uint8_t block[64]);
};

} // namespace odv
