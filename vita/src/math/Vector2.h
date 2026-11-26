#pragma once
// Port of com.osudroid.math.Vector2 (float components, Kotlin data-class equality).

#include "math/KotlinCompat.h"

namespace odv {

struct Vector2 {
    float x = 0.f;
    float y = 0.f;

    constexpr Vector2() = default;
    constexpr Vector2(float x_, float y_) : x(x_), y(y_) {}
    constexpr explicit Vector2(float v) : x(v), y(v) {}
    Vector2(int x_, int y_) : x(static_cast<float>(x_)), y(static_cast<float>(y_)) {}

    float length() const { return kt::hypotF(x, y); }
    float lengthSquared() const { return x * x + y * y; }
    float dot(const Vector2& v) const { return x * v.x + y * v.y; }
    float getDistance(const Vector2& v) const { return kt::hypotF(v.x - x, v.y - y); }
    float getDistanceSquared(const Vector2& v) const {
        float dx = v.x - x;
        float dy = v.y - y;
        return dx * dx + dy * dy;
    }

    Vector2 operator+(const Vector2& v) const { return {x + v.x, y + v.y}; }
    Vector2 operator-(const Vector2& v) const { return {x - v.x, y - v.y}; }
    Vector2 operator*(float s) const { return {x * s, y * s}; }
    Vector2 operator-() const { return {-x, -y}; }
    Vector2& operator+=(const Vector2& v) { x += v.x; y += v.y; return *this; }
    Vector2& operator-=(const Vector2& v) { x -= v.x; y -= v.y; return *this; }

    bool operator==(const Vector2& v) const { return kt::floatEq(x, v.x) && kt::floatEq(y, v.y); }
    bool operator!=(const Vector2& v) const { return !(*this == v); }
};

} // namespace odv
