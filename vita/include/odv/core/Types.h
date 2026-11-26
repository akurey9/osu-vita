#pragma once
#include <cstdint>
#include <cstddef>

namespace odv {

struct Vec2 { float x = 0.f, y = 0.f; };
struct Rect { float x = 0.f, y = 0.f, w = 0.f, h = 0.f; };
struct Color { uint8_t r = 255, g = 255, b = 255, a = 255; };

// Error code used across platform/net layers (no exceptions: -fno-exceptions).
enum class Status : int32_t {
    Ok = 0,
    Unsupported,      // feature unavailable on this backend (e.g. official online auth)
    NotFound,
    IoError,
    NetworkError,
    TlsError,
    OutOfMemory,
    InvalidArgument,
    Cancelled,
    ServerError,
};

constexpr int kScreenWidth  = 960;
constexpr int kScreenHeight = 544;

// osu! playfield in osu!pixels.
constexpr float kPlayfieldWidth  = 512.f;
constexpr float kPlayfieldHeight = 384.f;

} // namespace odv
