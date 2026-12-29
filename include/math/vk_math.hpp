#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

#if !defined(AIM_MATH_FORCE_SCALAR)
#if defined(__AVX2__)
#define AIM_MATH_AVX2 1
#define AIM_MATH_SSE 1
#include <immintrin.h>
#if defined(__FMA__)
#define AIM_MATH_FMA 1
#endif
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#define AIM_MATH_SSE 1
#include <emmintrin.h>
#if defined(__SSE4_1__)
#define AIM_MATH_SSE41 1
#include <smmintrin.h>
#endif
#elif defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
#define AIM_MATH_NEON 1
#include <arm_neon.h>
#else
#define AIM_MATH_SCALAR 1
#endif
#else
#define AIM_MATH_SCALAR 1
#endif

namespace aim::math {

// World space: right-handed (+X right, +Y up, -Z forward), matching glTF 2.0.
// Matrices: column-major (col[0..3]), matching GLSL mat4 without transpose.
// Vulkan clip space: X in [-1, 1], Y-down (-1 top, +1 bottom), Z in [0, 1].
// Because Y-down is baked into projection (col[1].y < 0) with a positive viewport height,
// right-handed CCW triangles in world space map to negative signed framebuffer area,
// which Vulkan defines as VK_FRONT_FACE_COUNTER_CLOCKWISE.

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTwoPi = 6.28318530717958647692f;
inline constexpr float kHalfPi = 1.57079632679489661923f;
inline constexpr float kInvPi = 0.31830988618379067154f;
inline constexpr float kDegToRad = kPi / 180.0f;
inline constexpr float kRadToDeg = 180.0f / kPi;
inline constexpr float kEpsilon = 1.0e-6f;

constexpr const char* simd_backend_name() noexcept {
#if defined(AIM_MATH_AVX2)
    return "AVX2";
#elif defined(AIM_MATH_SSE)
    return "SSE2";
#elif defined(AIM_MATH_NEON)
    return "NEON";
#else
    return "Scalar";
#endif
}

constexpr float radians(float degrees) noexcept {
    return degrees * kDegToRad;
}
constexpr float degrees(float rad) noexcept {
    return rad * kRadToDeg;
}

constexpr float clamp(float value, float lo, float hi) noexcept {
    return value < lo ? lo : (value > hi ? hi : value);
}

constexpr float saturate(float value) noexcept {
    return clamp(value, 0.0f, 1.0f);
}

constexpr float lerp(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

inline bool approx_equal(float a, float b, float eps = 1.0e-5f) noexcept {
    return std::fabs(a - b) <= eps;
}

struct alignas(8) vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr vec2() noexcept = default;
    constexpr explicit vec2(float s) noexcept : x(s), y(s) {}
    constexpr vec2(float px, float py) noexcept : x(px), y(py) {}

    constexpr float& operator[](std::size_t idx) noexcept { return idx == 0 ? x : y; }
    constexpr float operator[](std::size_t idx) const noexcept { return idx == 0 ? x : y; }

    constexpr vec2 operator-() const noexcept { return {-x, -y}; }
    constexpr vec2& operator+=(const vec2& rhs) noexcept {
        x += rhs.x;
        y += rhs.y;
        return *this;
    }
    constexpr vec2& operator-=(const vec2& rhs) noexcept {
        x -= rhs.x;
        y -= rhs.y;
        return *this;
    }
    constexpr vec2& operator*=(float s) noexcept {
        x *= s;
        y *= s;
        return *this;
    }
    constexpr vec2& operator/=(float s) noexcept {
        const float inv = 1.0f / s;
        x *= inv;
        y *= inv;
        return *this;
    }
};

constexpr vec2 operator+(const vec2& a, const vec2& b) noexcept {
    return {a.x + b.x, a.y + b.y};
}
constexpr vec2 operator-(const vec2& a, const vec2& b) noexcept {
    return {a.x - b.x, a.y - b.y};
}
constexpr vec2 operator*(const vec2& a, const vec2& b) noexcept {
    return {a.x * b.x, a.y * b.y};
}
constexpr vec2 operator/(const vec2& a, const vec2& b) noexcept {
    return {a.x / b.x, a.y / b.y};
}
constexpr vec2 operator*(const vec2& v, float s) noexcept {
    return {v.x * s, v.y * s};
}
constexpr vec2 operator*(float s, const vec2& v) noexcept {
    return {v.x * s, v.y * s};
}
constexpr vec2 operator/(const vec2& v, float s) noexcept {
    const float inv = 1.0f / s;
    return {v.x * inv, v.y * inv};
}

constexpr float dot(const vec2& a, const vec2& b) noexcept {
    return a.x * b.x + a.y * b.y;
}
constexpr float length_sq(const vec2& v) noexcept {
    return dot(v, v);
}
inline float length(const vec2& v) noexcept {
    return std::sqrt(length_sq(v));
}

inline vec2 normalize(const vec2& v) noexcept {
    const float len = length(v);
    return len > kEpsilon ? (v / len) : vec2{0.0f, 0.0f};
}

constexpr vec2 lerp(const vec2& a, const vec2& b, float t) noexcept {
    return {lerp(a.x, b.x, t), lerp(a.y, b.y, t)};
}

struct alignas(4) vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr vec3() noexcept = default;
    constexpr explicit vec3(float s) noexcept : x(s), y(s), z(s) {}
    constexpr vec3(float px, float py, float pz) noexcept : x(px), y(py), z(pz) {}
    constexpr vec3(const vec2& v, float pz) noexcept : x(v.x), y(v.y), z(pz) {}

    constexpr float& operator[](std::size_t idx) noexcept {
        return idx == 0 ? x : (idx == 1 ? y : z);
    }
    constexpr float operator[](std::size_t idx) const noexcept {
        return idx == 0 ? x : (idx == 1 ? y : z);
    }

    constexpr vec2 xy() const noexcept { return {x, y}; }
    constexpr vec3 operator-() const noexcept { return {-x, -y, -z}; }

    constexpr vec3& operator+=(const vec3& rhs) noexcept {
        x += rhs.x;
        y += rhs.y;
        z += rhs.z;
        return *this;
    }
    constexpr vec3& operator-=(const vec3& rhs) noexcept {
        x -= rhs.x;
        y -= rhs.y;
        z -= rhs.z;
        return *this;
    }
    constexpr vec3& operator*=(float s) noexcept {
        x *= s;
        y *= s;
        z *= s;
        return *this;
    }
    constexpr vec3& operator/=(float s) noexcept {
        const float inv = 1.0f / s;
        x *= inv;
        y *= inv;
        z *= inv;
        return *this;
    }
};

constexpr vec3 operator+(const vec3& a, const vec3& b) noexcept {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
constexpr vec3 operator-(const vec3& a, const vec3& b) noexcept {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
constexpr vec3 operator*(const vec3& a, const vec3& b) noexcept {
    return {a.x * b.x, a.y * b.y, a.z * b.z};
}
constexpr vec3 operator/(const vec3& a, const vec3& b) noexcept {
    return {a.x / b.x, a.y / b.y, a.z / b.z};
}
constexpr vec3 operator*(const vec3& v, float s) noexcept {
    return {v.x * s, v.y * s, v.z * s};
}
constexpr vec3 operator*(float s, const vec3& v) noexcept {
    return {v.x * s, v.y * s, v.z * s};
}
constexpr vec3 operator/(const vec3& v, float s) noexcept {
    const float inv = 1.0f / s;
    return {v.x * inv, v.y * inv, v.z * inv};
}

constexpr float dot(const vec3& a, const vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

constexpr vec3 cross(const vec3& a, const vec3& b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

constexpr float length_sq(const vec3& v) noexcept {
    return dot(v, v);
}
inline float length(const vec3& v) noexcept {
    return std::sqrt(length_sq(v));
}
inline float distance_sq(const vec3& a, const vec3& b) noexcept {
    return length_sq(a - b);
}
inline float distance(const vec3& a, const vec3& b) noexcept {
    return length(a - b);
}

inline vec3 normalize(const vec3& v) noexcept {
    const float len = length(v);
    return len > kEpsilon ? (v / len) : vec3{0.0f, 0.0f, 0.0f};
}

inline vec3 safe_normalize(const vec3& v, const vec3& fallback) noexcept {
    const float len = length(v);
    return len > kEpsilon ? (v / len) : fallback;
}

constexpr vec3 min_vec(const vec3& a, const vec3& b) noexcept {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}

constexpr vec3 max_vec(const vec3& a, const vec3& b) noexcept {
    return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}

inline vec3 abs_vec(const vec3& v) noexcept {
    return {std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)};
}

constexpr vec3 lerp(const vec3& a, const vec3& b, float t) noexcept {
    return {lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.z, b.z, t)};
}

constexpr vec3 reflect(const vec3& incident, const vec3& normal) noexcept {
    return incident - 2.0f * dot(incident, normal) * normal;
}

struct alignas(16) vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    constexpr vec4() noexcept = default;
    constexpr explicit vec4(float s) noexcept : x(s), y(s), z(s), w(s) {}
    constexpr vec4(float px, float py, float pz, float pw) noexcept : x(px), y(py), z(pz), w(pw) {}
    constexpr vec4(const vec3& v, float pw) noexcept : x(v.x), y(v.y), z(v.z), w(pw) {}
    constexpr vec4(const vec2& a, const vec2& b) noexcept : x(a.x), y(a.y), z(b.x), w(b.y) {}

    constexpr float& operator[](std::size_t idx) noexcept {
        return idx == 0 ? x : (idx == 1 ? y : (idx == 2 ? z : w));
    }
    constexpr float operator[](std::size_t idx) const noexcept {
        return idx == 0 ? x : (idx == 1 ? y : (idx == 2 ? z : w));
    }

    constexpr vec2 xy() const noexcept { return {x, y}; }
    constexpr vec3 xyz() const noexcept { return {x, y, z}; }
    constexpr vec4 operator-() const noexcept { return {-x, -y, -z, -w}; }

    vec4& operator+=(const vec4& rhs) noexcept;
    vec4& operator-=(const vec4& rhs) noexcept;
    vec4& operator*=(float s) noexcept;
    vec4& operator/=(float s) noexcept;
};

namespace detail {

#if defined(AIM_MATH_SSE)
inline __m128 load_vec4(const vec4& v) noexcept {
    return _mm_load_ps(&v.x);
}

inline vec4 store_vec4(__m128 r) noexcept {
    vec4 out;
    _mm_store_ps(&out.x, r);
    return out;
}

inline __m128 fmadd_ps(__m128 a, __m128 b, __m128 c) noexcept {
#if defined(AIM_MATH_FMA)
    return _mm_fmadd_ps(a, b, c);
#else
    return _mm_add_ps(_mm_mul_ps(a, b), c);
#endif
}

inline float hsum_ps(__m128 v) noexcept {
    const __m128 shuf = _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 3, 0, 1));
    const __m128 sums = _mm_add_ps(v, shuf);
    const __m128 shuf2 = _mm_movehl_ps(shuf, sums);
    const __m128 total = _mm_add_ss(sums, shuf2);
    return _mm_cvtss_f32(total);
}
#elif defined(AIM_MATH_NEON)
inline float32x4_t load_vec4(const vec4& v) noexcept {
    return vld1q_f32(&v.x);
}

inline vec4 store_vec4(float32x4_t r) noexcept {
    vec4 out;
    vst1q_f32(&out.x, r);
    return out;
}

inline float hsum_f32x4(float32x4_t v) noexcept {
#if defined(__aarch64__) || defined(_M_ARM64)
    return vaddvq_f32(v);
#else
    const float32x2_t pair = vadd_f32(vget_low_f32(v), vget_high_f32(v));
    return vget_lane_f32(vpadd_f32(pair, pair), 0);
#endif
}
#endif

} // namespace detail

inline vec4 operator+(const vec4& a, const vec4& b) noexcept {
#if defined(AIM_MATH_SSE)
    return detail::store_vec4(_mm_add_ps(detail::load_vec4(a), detail::load_vec4(b)));
#elif defined(AIM_MATH_NEON)
    return detail::store_vec4(vaddq_f32(detail::load_vec4(a), detail::load_vec4(b)));
#else
    return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
#endif
}

inline vec4 operator-(const vec4& a, const vec4& b) noexcept {
#if defined(AIM_MATH_SSE)
    return detail::store_vec4(_mm_sub_ps(detail::load_vec4(a), detail::load_vec4(b)));
#elif defined(AIM_MATH_NEON)
    return detail::store_vec4(vsubq_f32(detail::load_vec4(a), detail::load_vec4(b)));
#else
    return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
#endif
}

inline vec4 operator*(const vec4& a, const vec4& b) noexcept {
#if defined(AIM_MATH_SSE)
    return detail::store_vec4(_mm_mul_ps(detail::load_vec4(a), detail::load_vec4(b)));
#elif defined(AIM_MATH_NEON)
    return detail::store_vec4(vmulq_f32(detail::load_vec4(a), detail::load_vec4(b)));
#else
    return {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};
#endif
}

inline vec4 operator/(const vec4& a, const vec4& b) noexcept {
#if defined(AIM_MATH_SSE)
    return detail::store_vec4(_mm_div_ps(detail::load_vec4(a), detail::load_vec4(b)));
#elif defined(AIM_MATH_NEON) && (defined(__aarch64__) || defined(_M_ARM64))
    return detail::store_vec4(vdivq_f32(detail::load_vec4(a), detail::load_vec4(b)));
#else
    return {a.x / b.x, a.y / b.y, a.z / b.z, a.w / b.w};
#endif
}

inline vec4 operator*(const vec4& v, float s) noexcept {
#if defined(AIM_MATH_SSE)
    return detail::store_vec4(_mm_mul_ps(detail::load_vec4(v), _mm_set1_ps(s)));
#elif defined(AIM_MATH_NEON)
    return detail::store_vec4(vmulq_n_f32(detail::load_vec4(v), s));
#else
    return {v.x * s, v.y * s, v.z * s, v.w * s};
#endif
}

inline vec4 operator*(float s, const vec4& v) noexcept {
    return v * s;
}

inline vec4 operator/(const vec4& v, float s) noexcept {
    return v * (1.0f / s);
}

inline vec4& vec4::operator+=(const vec4& rhs) noexcept {
    *this = *this + rhs;
    return *this;
}
inline vec4& vec4::operator-=(const vec4& rhs) noexcept {
    *this = *this - rhs;
    return *this;
}
inline vec4& vec4::operator*=(float s) noexcept {
    *this = *this * s;
    return *this;
}
inline vec4& vec4::operator/=(float s) noexcept {
    *this = *this / s;
    return *this;
}

inline vec4 min_vec(const vec4& a, const vec4& b) noexcept {
#if defined(AIM_MATH_SSE)
    return detail::store_vec4(_mm_min_ps(detail::load_vec4(a), detail::load_vec4(b)));
#elif defined(AIM_MATH_NEON)
    return detail::store_vec4(vminq_f32(detail::load_vec4(a), detail::load_vec4(b)));
#else
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)};
#endif
}

inline vec4 max_vec(const vec4& a, const vec4& b) noexcept {
#if defined(AIM_MATH_SSE)
    return detail::store_vec4(_mm_max_ps(detail::load_vec4(a), detail::load_vec4(b)));
#elif defined(AIM_MATH_NEON)
    return detail::store_vec4(vmaxq_f32(detail::load_vec4(a), detail::load_vec4(b)));
#else
    return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)};
#endif
}

inline float dot(const vec4& a, const vec4& b) noexcept {
#if defined(AIM_MATH_SSE41)
    return _mm_cvtss_f32(_mm_dp_ps(detail::load_vec4(a), detail::load_vec4(b), 0xFF));
#elif defined(AIM_MATH_SSE)
    return detail::hsum_ps(_mm_mul_ps(detail::load_vec4(a), detail::load_vec4(b)));
#elif defined(AIM_MATH_NEON)
    return detail::hsum_f32x4(vmulq_f32(detail::load_vec4(a), detail::load_vec4(b)));
#else
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
#endif
}

inline float length_sq(const vec4& v) noexcept {
    return dot(v, v);
}
inline float length(const vec4& v) noexcept {
    return std::sqrt(length_sq(v));
}

inline vec4 normalize(const vec4& v) noexcept {
    const float len = length(v);
    return len > kEpsilon ? (v / len) : vec4{0.0f, 0.0f, 0.0f, 0.0f};
}

inline vec4 lerp(const vec4& a, const vec4& b, float t) noexcept {
    return a + (b - a) * t;
}

struct alignas(16) mat4;

struct alignas(16) quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;

    constexpr quat() noexcept = default;
    constexpr quat(float px, float py, float pz, float pw) noexcept : x(px), y(py), z(pz), w(pw) {}

    static constexpr quat identity() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }

    static inline quat from_axis_angle(const vec3& axis, float angle_rad) noexcept {
        const vec3 n = normalize(axis);
        const float half = angle_rad * 0.5f;
        const float s = std::sin(half);
        const float c = std::cos(half);
        return {n.x * s, n.y * s, n.z * s, c};
    }

    // FPS orientation order: R_y(yaw) * R_x(pitch) * R_z(roll).
    static inline quat from_euler_yxz(float yaw_rad, float pitch_rad,
                                      float roll_rad = 0.0f) noexcept {
        const quat qy = from_axis_angle({0.0f, 1.0f, 0.0f}, yaw_rad);
        const quat qx = from_axis_angle({1.0f, 0.0f, 0.0f}, pitch_rad);
        const quat qz = from_axis_angle({0.0f, 0.0f, 1.0f}, roll_rad);
        return qy * qx * qz;
    }

    constexpr quat conjugate() const noexcept { return {-x, -y, -z, w}; }

    inline quat operator*(const quat& rhs) const noexcept {
        return {
            w * rhs.x + x * rhs.w + y * rhs.z - z * rhs.y,
            w * rhs.y - x * rhs.z + y * rhs.w + z * rhs.x,
            w * rhs.z + x * rhs.y - y * rhs.x + z * rhs.w,
            w * rhs.w - x * rhs.x - y * rhs.y - z * rhs.z,
        };
    }

    inline vec3 rotate(const vec3& v) const noexcept {
        const vec3 qv{x, y, z};
        const vec3 t = 2.0f * cross(qv, v);
        return v + w * t + cross(qv, t);
    }

    inline mat4 to_mat4() const noexcept;
    static inline quat from_mat4(const mat4& m) noexcept;
};

inline float dot(const quat& a, const quat& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

inline quat normalize(const quat& q) noexcept {
    const float len = std::sqrt(dot(q, q));
    if (len <= kEpsilon) {
        return quat::identity();
    }
    const float inv = 1.0f / len;
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

inline quat inverse(const quat& q) noexcept {
    const float len_sq = dot(q, q);
    if (len_sq <= kEpsilon) {
        return quat::identity();
    }
    const float inv = 1.0f / len_sq;
    return {-q.x * inv, -q.y * inv, -q.z * inv, q.w * inv};
}

inline quat nlerp(const quat& a, const quat& b, float t) noexcept {
    const float sign = dot(a, b) < 0.0f ? -1.0f : 1.0f;
    return normalize(quat{
        lerp(a.x, b.x * sign, t),
        lerp(a.y, b.y * sign, t),
        lerp(a.z, b.z * sign, t),
        lerp(a.w, b.w * sign, t),
    });
}

inline quat slerp(const quat& a, const quat& b, float t) noexcept {
    float cos_theta = dot(a, b);
    quat target = b;
    if (cos_theta < 0.0f) {
        cos_theta = -cos_theta;
        target = {-b.x, -b.y, -b.z, -b.w};
    }
    if (cos_theta > 0.9995f) {
        return nlerp(a, target, t);
    }

    cos_theta = clamp(cos_theta, -1.0f, 1.0f);
    const float theta = std::acos(cos_theta);
    const float sin_theta = std::sin(theta);
    const float wa = std::sin((1.0f - t) * theta) / sin_theta;
    const float wb = std::sin(t * theta) / sin_theta;
    return normalize(quat{
        a.x * wa + target.x * wb,
        a.y * wa + target.y * wb,
        a.z * wa + target.z * wb,
        a.w * wa + target.w * wb,
    });
}

struct mat3 {
    vec3 col[3]{
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
    };

    constexpr vec3& operator[](std::size_t c) noexcept { return col[c]; }
    constexpr const vec3& operator[](std::size_t c) const noexcept { return col[c]; }

    static constexpr mat3 identity() noexcept { return {}; }
};

constexpr vec3 operator*(const mat3& m, const vec3& v) noexcept {
    return m.col[0] * v.x + m.col[1] * v.y + m.col[2] * v.z;
}

constexpr mat3 operator*(const mat3& a, const mat3& b) noexcept {
    return {{a * b.col[0], a * b.col[1], a * b.col[2]}};
}

constexpr mat3 transpose(const mat3& m) noexcept {
    return {{
        {m.col[0].x, m.col[1].x, m.col[2].x},
        {m.col[0].y, m.col[1].y, m.col[2].y},
        {m.col[0].z, m.col[1].z, m.col[2].z},
    }};
}

// 3x4 std140-padded matrix matching GLSL mat3 uniform buffer alignment (16 bytes per column).
struct alignas(16) mat3x4_std140 {
    vec4 col[3]{
        {1.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f, 0.0f},
    };
};

struct alignas(16) mat4 {
    vec4 col[4]{
        {1.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };

    constexpr mat4() noexcept = default;
    constexpr mat4(const vec4& c0, const vec4& c1, const vec4& c2, const vec4& c3) noexcept
        : col{c0, c1, c2, c3} {}

    constexpr vec4& operator[](std::size_t c) noexcept { return col[c]; }
    constexpr const vec4& operator[](std::size_t c) const noexcept { return col[c]; }

    constexpr const float* data() const noexcept { return &col[0].x; }
    constexpr float* data() noexcept { return &col[0].x; }

    static constexpr mat4 identity() noexcept { return {}; }

    static constexpr mat4 translation(const vec3& t) noexcept {
        return {
            {1.0f, 0.0f, 0.0f, 0.0f},
            {0.0f, 1.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, 1.0f, 0.0f},
            {t.x, t.y, t.z, 1.0f},
        };
    }

    static constexpr mat4 scale(const vec3& s) noexcept {
        return {
            {s.x, 0.0f, 0.0f, 0.0f},
            {0.0f, s.y, 0.0f, 0.0f},
            {0.0f, 0.0f, s.z, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    static inline mat4 rotation_x(float rad) noexcept {
        const float c = std::cos(rad);
        const float s = std::sin(rad);
        return {
            {1.0f, 0.0f, 0.0f, 0.0f},
            {0.0f, c, s, 0.0f},
            {0.0f, -s, c, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    static inline mat4 rotation_y(float rad) noexcept {
        const float c = std::cos(rad);
        const float s = std::sin(rad);
        return {
            {c, 0.0f, -s, 0.0f},
            {0.0f, 1.0f, 0.0f, 0.0f},
            {s, 0.0f, c, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    static inline mat4 rotation_z(float rad) noexcept {
        const float c = std::cos(rad);
        const float s = std::sin(rad);
        return {
            {c, s, 0.0f, 0.0f},
            {-s, c, 0.0f, 0.0f},
            {0.0f, 0.0f, 1.0f, 0.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
        };
    }

    static inline mat4 rotation_axis_angle(const vec3& axis, float rad) noexcept {
        return quat::from_axis_angle(axis, rad).to_mat4();
    }

    static inline mat4 trs(const vec3& pos, const quat& rot, const vec3& scl) noexcept {
        mat4 m = rot.to_mat4();
        m.col[0] *= scl.x;
        m.col[1] *= scl.y;
        m.col[2] *= scl.z;
        m.col[3] = {pos.x, pos.y, pos.z, 1.0f};
        return m;
    }

    static inline mat4 look_at(const vec3& eye, const vec3& target,
                               const vec3& world_up = {0.0f, 1.0f, 0.0f}) noexcept {
        const vec3 f = normalize(target - eye);
        const vec3 r = normalize(cross(f, world_up));
        const vec3 u = cross(r, f);
        return {
            {r.x, u.x, -f.x, 0.0f},
            {r.y, u.y, -f.y, 0.0f},
            {r.z, u.z, -f.z, 0.0f},
            {-dot(r, eye), -dot(u, eye), dot(f, eye), 1.0f},
        };
    }

    // Standard right-handed Vulkan perspective: Y-down, depth [0, 1] (near=0, far=1).
    static inline mat4 perspective_vk(float fov_y_rad, float aspect, float near_z,
                                      float far_z) noexcept {
        const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
        const float inv_range = 1.0f / (near_z - far_z);
        return {
            {f / aspect, 0.0f, 0.0f, 0.0f},
            {0.0f, -f, 0.0f, 0.0f},
            {0.0f, 0.0f, far_z * inv_range, -1.0f},
            {0.0f, 0.0f, (far_z * near_z) * inv_range, 0.0f},
        };
    }

    // Finite Reverse-Z right-handed Vulkan perspective: Y-down, depth [1, 0] (near=1, far=0).
    static inline mat4 perspective_reverse_z_vk(float fov_y_rad, float aspect, float near_z,
                                                float far_z) noexcept {
        const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
        const float inv_range = 1.0f / (far_z - near_z);
        return {
            {f / aspect, 0.0f, 0.0f, 0.0f},
            {0.0f, -f, 0.0f, 0.0f},
            {0.0f, 0.0f, near_z * inv_range, -1.0f},
            {0.0f, 0.0f, (far_z * near_z) * inv_range, 0.0f},
        };
    }

    // Infinite Reverse-Z right-handed Vulkan perspective: Y-down, near=1, infinity=0.
    // Maximizes floating-point depth precision across all distances with zero far-plane clipping.
    static inline mat4 perspective_infinite_reverse_z_vk(float fov_y_rad, float aspect,
                                                         float near_z) noexcept {
        const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
        return {
            {f / aspect, 0.0f, 0.0f, 0.0f},
            {0.0f, -f, 0.0f, 0.0f},
            {0.0f, 0.0f, 0.0f, -1.0f},
            {0.0f, 0.0f, near_z, 0.0f},
        };
    }

    // Right-handed Vulkan orthographic: Y-down (top=-1, bottom=+1), depth [0, 1].
    static inline mat4 orthographic_vk(float left, float right, float bottom, float top,
                                       float near_z, float far_z) noexcept {
        const float inv_rl = 1.0f / (right - left);
        const float inv_tb = 1.0f / (top - bottom);
        const float inv_nf = 1.0f / (near_z - far_z);
        return {
            {2.0f * inv_rl, 0.0f, 0.0f, 0.0f},
            {0.0f, -2.0f * inv_tb, 0.0f, 0.0f},
            {0.0f, 0.0f, inv_nf, 0.0f},
            {-(right + left) * inv_rl, (top + bottom) * inv_tb, near_z * inv_nf, 1.0f},
        };
    }

    // Right-handed Vulkan Reverse-Z orthographic: Y-down, depth [1, 0] (near=1, far=0).
    static inline mat4 orthographic_reverse_z_vk(float left, float right, float bottom, float top,
                                                 float near_z, float far_z) noexcept {
        const float inv_rl = 1.0f / (right - left);
        const float inv_tb = 1.0f / (top - bottom);
        const float inv_fn = 1.0f / (far_z - near_z);
        return {
            {2.0f * inv_rl, 0.0f, 0.0f, 0.0f},
            {0.0f, -2.0f * inv_tb, 0.0f, 0.0f},
            {0.0f, 0.0f, inv_fn, 0.0f},
            {-(right + left) * inv_rl, (top + bottom) * inv_tb, far_z * inv_fn, 1.0f},
        };
    }
};

inline mat4 quat::to_mat4() const noexcept {
    const float xx = x * x;
    const float yy = y * y;
    const float zz = z * z;
    const float xy = x * y;
    const float xz = x * z;
    const float yz = y * z;
    const float wx = w * x;
    const float wy = w * y;
    const float wz = w * z;

    return {
        {1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy), 0.0f},
        {2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx), 0.0f},
        {2.0f * (xz + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy), 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };
}

inline quat quat::from_mat4(const mat4& m) noexcept {
    const float m00 = m.col[0].x;
    const float m11 = m.col[1].y;
    const float m22 = m.col[2].z;
    const float trace = m00 + m11 + m22;

    quat q;
    if (trace > 0.0f) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        const float inv_s = 1.0f / s;
        q.w = 0.25f * s;
        q.x = (m.col[1].z - m.col[2].y) * inv_s;
        q.y = (m.col[2].x - m.col[0].z) * inv_s;
        q.z = (m.col[0].y - m.col[1].x) * inv_s;
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        const float inv_s = 1.0f / s;
        q.w = (m.col[1].z - m.col[2].y) * inv_s;
        q.x = 0.25f * s;
        q.y = (m.col[1].x + m.col[0].y) * inv_s;
        q.z = (m.col[2].x + m.col[0].z) * inv_s;
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        const float inv_s = 1.0f / s;
        q.w = (m.col[2].x - m.col[0].z) * inv_s;
        q.x = (m.col[1].x + m.col[0].y) * inv_s;
        q.y = 0.25f * s;
        q.z = (m.col[2].y + m.col[1].z) * inv_s;
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        const float inv_s = 1.0f / s;
        q.w = (m.col[0].y - m.col[1].x) * inv_s;
        q.x = (m.col[2].x + m.col[0].z) * inv_s;
        q.y = (m.col[2].y + m.col[1].z) * inv_s;
        q.z = 0.25f * s;
    }
    return normalize(q);
}

inline vec4 operator*(const mat4& m, const vec4& v) noexcept {
#if defined(AIM_MATH_SSE)
    const __m128 vx = _mm_set1_ps(v.x);
    const __m128 vy = _mm_set1_ps(v.y);
    const __m128 vz = _mm_set1_ps(v.z);
    const __m128 vw = _mm_set1_ps(v.w);
    __m128 acc = _mm_mul_ps(detail::load_vec4(m.col[0]), vx);
    acc = detail::fmadd_ps(detail::load_vec4(m.col[1]), vy, acc);
    acc = detail::fmadd_ps(detail::load_vec4(m.col[2]), vz, acc);
    acc = detail::fmadd_ps(detail::load_vec4(m.col[3]), vw, acc);
    return detail::store_vec4(acc);
#elif defined(AIM_MATH_NEON)
    const float32x4_t vv = detail::load_vec4(v);
    float32x4_t acc = vmulq_laneq_f32(detail::load_vec4(m.col[0]), vv, 0);
    acc = vfmaq_laneq_f32(acc, detail::load_vec4(m.col[1]), vv, 1);
    acc = vfmaq_laneq_f32(acc, detail::load_vec4(m.col[2]), vv, 2);
    acc = vfmaq_laneq_f32(acc, detail::load_vec4(m.col[3]), vv, 3);
    return detail::store_vec4(acc);
#else
    return m.col[0] * v.x + m.col[1] * v.y + m.col[2] * v.z + m.col[3] * v.w;
#endif
}

inline mat4 operator*(const mat4& a, const mat4& b) noexcept {
    mat4 out;
#if defined(AIM_MATH_AVX2)
    // Process two output columns per 256-bit register pass to halve loop latency.
    const auto dup128 = [](const vec4& v) noexcept -> __m256 {
        const __m128 c = detail::load_vec4(v);
        return _mm256_insertf128_ps(_mm256_castps128_ps256(c), c, 1);
    };
    const __m256 a0 = dup128(a.col[0]);
    const __m256 a1 = dup128(a.col[1]);
    const __m256 a2 = dup128(a.col[2]);
    const __m256 a3 = dup128(a.col[3]);

    const auto mul_two_cols = [&](const vec4& b_lo, vec4& out_lo) noexcept {
        const __m256 b_pair = _mm256_loadu_ps(&b_lo.x);
        const __m256 bx = _mm256_shuffle_ps(b_pair, b_pair, _MM_SHUFFLE(0, 0, 0, 0));
        const __m256 by = _mm256_shuffle_ps(b_pair, b_pair, _MM_SHUFFLE(1, 1, 1, 1));
        const __m256 bz = _mm256_shuffle_ps(b_pair, b_pair, _MM_SHUFFLE(2, 2, 2, 2));
        const __m256 bw = _mm256_shuffle_ps(b_pair, b_pair, _MM_SHUFFLE(3, 3, 3, 3));
#if defined(AIM_MATH_FMA)
        __m256 res = _mm256_mul_ps(a0, bx);
        res = _mm256_fmadd_ps(a1, by, res);
        res = _mm256_fmadd_ps(a2, bz, res);
        res = _mm256_fmadd_ps(a3, bw, res);
#else
        __m256 res = _mm256_add_ps(_mm256_mul_ps(a0, bx), _mm256_mul_ps(a1, by));
        res = _mm256_add_ps(res, _mm256_add_ps(_mm256_mul_ps(a2, bz), _mm256_mul_ps(a3, bw)));
#endif
        _mm256_storeu_ps(&out_lo.x, res);
    };

    mul_two_cols(b.col[0], out.col[0]);
    mul_two_cols(b.col[2], out.col[2]);
#elif defined(AIM_MATH_SSE)
    const __m128 a0 = detail::load_vec4(a.col[0]);
    const __m128 a1 = detail::load_vec4(a.col[1]);
    const __m128 a2 = detail::load_vec4(a.col[2]);
    const __m128 a3 = detail::load_vec4(a.col[3]);
    for (int i = 0; i < 4; ++i) {
        const __m128 bc = detail::load_vec4(b.col[i]);
        __m128 acc = _mm_mul_ps(a0, _mm_shuffle_ps(bc, bc, _MM_SHUFFLE(0, 0, 0, 0)));
        acc = detail::fmadd_ps(a1, _mm_shuffle_ps(bc, bc, _MM_SHUFFLE(1, 1, 1, 1)), acc);
        acc = detail::fmadd_ps(a2, _mm_shuffle_ps(bc, bc, _MM_SHUFFLE(2, 2, 2, 2)), acc);
        acc = detail::fmadd_ps(a3, _mm_shuffle_ps(bc, bc, _MM_SHUFFLE(3, 3, 3, 3)), acc);
        out.col[i] = detail::store_vec4(acc);
    }
#elif defined(AIM_MATH_NEON)
    const float32x4_t a0 = detail::load_vec4(a.col[0]);
    const float32x4_t a1 = detail::load_vec4(a.col[1]);
    const float32x4_t a2 = detail::load_vec4(a.col[2]);
    const float32x4_t a3 = detail::load_vec4(a.col[3]);
    for (int i = 0; i < 4; ++i) {
        const float32x4_t bc = detail::load_vec4(b.col[i]);
        float32x4_t acc = vmulq_laneq_f32(a0, bc, 0);
        acc = vfmaq_laneq_f32(acc, a1, bc, 1);
        acc = vfmaq_laneq_f32(acc, a2, bc, 2);
        acc = vfmaq_laneq_f32(acc, a3, bc, 3);
        out.col[i] = detail::store_vec4(acc);
    }
#else
    for (int i = 0; i < 4; ++i) {
        out.col[i] = a * b.col[i];
    }
#endif
    return out;
}

inline vec3 transform_point(const mat4& m, const vec3& p) noexcept {
    const vec4 r = m * vec4{p, 1.0f};
    return (std::fabs(r.w) > kEpsilon && std::fabs(r.w - 1.0f) > kEpsilon) ? (r.xyz() / r.w)
                                                                           : r.xyz();
}

inline vec3 transform_direction(const mat4& m, const vec3& d) noexcept {
    return (m * vec4{d, 0.0f}).xyz();
}

inline mat4 transpose(const mat4& m) noexcept {
#if defined(AIM_MATH_SSE)
    __m128 c0 = detail::load_vec4(m.col[0]);
    __m128 c1 = detail::load_vec4(m.col[1]);
    __m128 c2 = detail::load_vec4(m.col[2]);
    __m128 c3 = detail::load_vec4(m.col[3]);
    _MM_TRANSPOSE4_PS(c0, c1, c2, c3);
    return {
        detail::store_vec4(c0),
        detail::store_vec4(c1),
        detail::store_vec4(c2),
        detail::store_vec4(c3),
    };
#else
    return {
        {m.col[0].x, m.col[1].x, m.col[2].x, m.col[3].x},
        {m.col[0].y, m.col[1].y, m.col[2].y, m.col[3].y},
        {m.col[0].z, m.col[1].z, m.col[2].z, m.col[3].z},
        {m.col[0].w, m.col[1].w, m.col[2].w, m.col[3].w},
    };
#endif
}

inline mat4 inverse_rigid(const mat4& m) noexcept {
    const vec3 r0{m.col[0].x, m.col[1].x, m.col[2].x};
    const vec3 r1{m.col[0].y, m.col[1].y, m.col[2].y};
    const vec3 r2{m.col[0].z, m.col[1].z, m.col[2].z};
    const vec3 t = m.col[3].xyz();
    return {
        {r0.x, r0.y, r0.z, 0.0f},
        {r1.x, r1.y, r1.z, 0.0f},
        {r2.x, r2.y, r2.z, 0.0f},
        {-dot(m.col[0].xyz(), t), -dot(m.col[1].xyz(), t), -dot(m.col[2].xyz(), t), 1.0f},
    };
}

inline bool try_inverse(const mat4& m, mat4& out) noexcept {
    const float a00 = m.col[0].x;
    const float a01 = m.col[0].y;
    const float a02 = m.col[0].z;
    const float a03 = m.col[0].w;
    const float a10 = m.col[1].x;
    const float a11 = m.col[1].y;
    const float a12 = m.col[1].z;
    const float a13 = m.col[1].w;
    const float a20 = m.col[2].x;
    const float a21 = m.col[2].y;
    const float a22 = m.col[2].z;
    const float a23 = m.col[2].w;
    const float a30 = m.col[3].x;
    const float a31 = m.col[3].y;
    const float a32 = m.col[3].z;
    const float a33 = m.col[3].w;

    const float b00 = a00 * a11 - a01 * a10;
    const float b01 = a00 * a12 - a02 * a10;
    const float b02 = a00 * a13 - a03 * a10;
    const float b03 = a01 * a12 - a02 * a11;
    const float b04 = a01 * a13 - a03 * a11;
    const float b05 = a02 * a13 - a03 * a12;
    const float b06 = a20 * a31 - a21 * a30;
    const float b07 = a20 * a32 - a22 * a30;
    const float b08 = a20 * a33 - a23 * a30;
    const float b09 = a21 * a32 - a22 * a31;
    const float b10 = a21 * a33 - a23 * a31;
    const float b11 = a22 * a33 - a23 * a32;

    const float det = b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;
    if (std::fabs(det) <= 1.0e-12f) {
        return false;
    }

    const float inv_det = 1.0f / det;
    out.col[0] = {
        (a11 * b11 - a12 * b10 + a13 * b09) * inv_det,
        (a02 * b10 - a01 * b11 - a03 * b09) * inv_det,
        (a31 * b05 - a32 * b04 + a33 * b03) * inv_det,
        (a22 * b04 - a21 * b05 - a23 * b03) * inv_det,
    };
    out.col[1] = {
        (a12 * b08 - a10 * b11 - a13 * b07) * inv_det,
        (a00 * b11 - a02 * b08 + a03 * b07) * inv_det,
        (a32 * b02 - a30 * b05 - a33 * b01) * inv_det,
        (a20 * b05 - a22 * b02 + a23 * b01) * inv_det,
    };
    out.col[2] = {
        (a10 * b10 - a11 * b08 + a13 * b06) * inv_det,
        (a01 * b08 - a00 * b10 - a03 * b06) * inv_det,
        (a30 * b04 - a31 * b02 + a33 * b00) * inv_det,
        (a21 * b02 - a20 * b04 - a23 * b00) * inv_det,
    };
    out.col[3] = {
        (a11 * b07 - a10 * b09 - a12 * b06) * inv_det,
        (a00 * b09 - a01 * b07 + a02 * b06) * inv_det,
        (a31 * b01 - a30 * b03 - a32 * b00) * inv_det,
        (a20 * b03 - a21 * b01 + a22 * b00) * inv_det,
    };
    return true;
}

inline mat4 inverse(const mat4& m) noexcept {
    mat4 inv;
    return try_inverse(m, inv) ? inv : mat4::identity();
}

inline float determinant(const mat4& m) noexcept {
    const float b00 = m.col[0].x * m.col[1].y - m.col[0].y * m.col[1].x;
    const float b01 = m.col[0].x * m.col[1].z - m.col[0].z * m.col[1].x;
    const float b02 = m.col[0].x * m.col[1].w - m.col[0].w * m.col[1].x;
    const float b03 = m.col[0].y * m.col[1].z - m.col[0].z * m.col[1].y;
    const float b04 = m.col[0].y * m.col[1].w - m.col[0].w * m.col[1].y;
    const float b05 = m.col[0].z * m.col[1].w - m.col[0].w * m.col[1].z;
    const float b06 = m.col[2].x * m.col[3].y - m.col[2].y * m.col[3].x;
    const float b07 = m.col[2].x * m.col[3].z - m.col[2].z * m.col[3].x;
    const float b08 = m.col[2].x * m.col[3].w - m.col[2].w * m.col[3].x;
    const float b09 = m.col[2].y * m.col[3].z - m.col[2].z * m.col[3].y;
    const float b10 = m.col[2].y * m.col[3].w - m.col[2].w * m.col[3].y;
    const float b11 = m.col[2].z * m.col[3].w - m.col[2].w * m.col[3].z;
    return b00 * b11 - b01 * b10 + b02 * b09 + b03 * b08 - b04 * b07 + b05 * b06;
}

// Inverse-transpose of upper-left 3x3, packed into std140 mat3x4 columns.
inline mat3x4_std140 normal_matrix_std140(const mat4& model) noexcept {
    const vec3 c0 = model.col[0].xyz();
    const vec3 c1 = model.col[1].xyz();
    const vec3 c2 = model.col[2].xyz();
    const vec3 r0 = cross(c1, c2);
    const vec3 r1 = cross(c2, c0);
    const vec3 r2 = cross(c0, c1);
    const float det = dot(c0, r0);
    if (std::fabs(det) <= 1.0e-12f) {
        return {};
    }
    const float inv_det = 1.0f / det;
    return {{
        vec4{r0 * inv_det, 0.0f},
        vec4{r1 * inv_det, 0.0f},
        vec4{r2 * inv_det, 0.0f},
    }};
}

struct Ray {
    vec3 origin{};
    vec3 direction{0.0f, 0.0f, -1.0f};

    constexpr vec3 at(float t) const noexcept { return origin + direction * t; }
};

struct alignas(16) Plane {
    vec4 abcd{0.0f, 1.0f, 0.0f, 0.0f};

    constexpr vec3 normal() const noexcept { return abcd.xyz(); }
    constexpr float d() const noexcept { return abcd.w; }
    constexpr float signed_distance(const vec3& p) const noexcept {
        return dot(abcd.xyz(), p) + abcd.w;
    }

    inline Plane normalized() const noexcept {
        const float len = length(abcd.xyz());
        if (len <= kEpsilon) {
            // Preserve degenerate planes (e.g. infinite reverse-Z far plane) as always-inside.
            return {{0.0f, 0.0f, 0.0f, abcd.w >= 0.0f ? 1.0f : -1.0f}};
        }
        return {abcd / len};
    }
};

struct Sphere {
    vec3 center{};
    float radius = 0.5f;
};

struct Capsule {
    vec3 a{0.0f, -0.5f, 0.0f};
    vec3 b{0.0f, 0.5f, 0.0f};
    float radius = 0.25f;
};

struct AABB {
    vec3 min{std::numeric_limits<float>::max()};
    vec3 max{std::numeric_limits<float>::lowest()};

    static constexpr AABB empty() noexcept { return {}; }
    static constexpr AABB from_center_extents(const vec3& c, const vec3& half_extents) noexcept {
        return {c - half_extents, c + half_extents};
    }

    constexpr bool valid() const noexcept {
        return min.x <= max.x && min.y <= max.y && min.z <= max.z;
    }
    constexpr vec3 center() const noexcept { return (min + max) * 0.5f; }
    constexpr vec3 extents() const noexcept { return (max - min) * 0.5f; }
    constexpr vec3 size() const noexcept { return max - min; }

    constexpr void expand(const vec3& p) noexcept {
        min = min_vec(min, p);
        max = max_vec(max, p);
    }

    constexpr void merge(const AABB& other) noexcept {
        min = min_vec(min, other.min);
        max = max_vec(max, other.max);
    }

    constexpr bool contains(const vec3& p) const noexcept {
        return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z &&
               p.z <= max.z;
    }

    constexpr bool intersects(const AABB& other) const noexcept {
        return min.x <= other.max.x && max.x >= other.min.x && min.y <= other.max.y &&
               max.y >= other.min.y && min.z <= other.max.z && max.z >= other.min.z;
    }

    // Arvo's tight AABB transform: exact bounding box of all 8 transformed corners.
    inline AABB transformed(const mat4& m) const noexcept {
        const vec3 c = center();
        const vec3 e = extents();
        const vec3 new_c = transform_point(m, c);
        const vec3 abs_c0 = abs_vec(m.col[0].xyz());
        const vec3 abs_c1 = abs_vec(m.col[1].xyz());
        const vec3 abs_c2 = abs_vec(m.col[2].xyz());
        const vec3 new_e = abs_c0 * e.x + abs_c1 * e.y + abs_c2 * e.z;
        return {new_c - new_e, new_c + new_e};
    }
};

struct Frustum {
    enum Side : std::size_t { Left = 0, Right = 1, Bottom = 2, Top = 3, Near = 4, Far = 5 };

    Plane planes[6]{};

    // Gribb-Hartmann extraction for Vulkan [0, 1] clip space (Y-down: -1 top, +1 bottom).
    static inline Frustum from_view_proj_vk(const mat4& vp) noexcept {
        const vec4 r0{vp.col[0].x, vp.col[1].x, vp.col[2].x, vp.col[3].x};
        const vec4 r1{vp.col[0].y, vp.col[1].y, vp.col[2].y, vp.col[3].y};
        const vec4 r2{vp.col[0].z, vp.col[1].z, vp.col[2].z, vp.col[3].z};
        const vec4 r3{vp.col[0].w, vp.col[1].w, vp.col[2].w, vp.col[3].w};

        Frustum f;
        f.planes[Left] = Plane{r3 + r0}.normalized();
        f.planes[Right] = Plane{r3 - r0}.normalized();
        f.planes[Top] = Plane{r3 + r1}.normalized();
        f.planes[Bottom] = Plane{r3 - r1}.normalized();
        f.planes[Near] = Plane{r2}.normalized();
        f.planes[Far] = Plane{r3 - r2}.normalized();
        return f;
    }

    // Gribb-Hartmann extraction for finite or infinite Reverse-Z Vulkan [1, 0] clip space.
    static inline Frustum from_view_proj_reverse_z_vk(const mat4& vp) noexcept {
        const vec4 r0{vp.col[0].x, vp.col[1].x, vp.col[2].x, vp.col[3].x};
        const vec4 r1{vp.col[0].y, vp.col[1].y, vp.col[2].y, vp.col[3].y};
        const vec4 r2{vp.col[0].z, vp.col[1].z, vp.col[2].z, vp.col[3].z};
        const vec4 r3{vp.col[0].w, vp.col[1].w, vp.col[2].w, vp.col[3].w};

        Frustum f;
        f.planes[Left] = Plane{r3 + r0}.normalized();
        f.planes[Right] = Plane{r3 - r0}.normalized();
        f.planes[Top] = Plane{r3 + r1}.normalized();
        f.planes[Bottom] = Plane{r3 - r1}.normalized();
        f.planes[Near] = Plane{r3 - r2}.normalized();
        f.planes[Far] = Plane{r2}.normalized();
        return f;
    }

    inline bool contains_point(const vec3& p) const noexcept {
        for (const Plane& plane : planes) {
            if (plane.signed_distance(p) < 0.0f) {
                return false;
            }
        }
        return true;
    }

    inline bool intersects_sphere(const Sphere& s) const noexcept {
        for (const Plane& plane : planes) {
            if (plane.signed_distance(s.center) < -s.radius) {
                return false;
            }
        }
        return true;
    }

    inline bool intersects_aabb(const AABB& box) const noexcept {
        const vec3 c = box.center();
        const vec3 e = box.extents();
        for (const Plane& plane : planes) {
            const vec3 n = plane.normal();
            const float r = dot(abs_vec(n), e);
            if (plane.signed_distance(c) < -r) {
                return false;
            }
        }
        return true;
    }
};

// Analytical ray-sphere intersection. Requires normalized ray.direction.
inline bool intersect_ray_sphere(const Ray& ray, const Sphere& sphere, float& out_t) noexcept {
    const vec3 oc = ray.origin - sphere.center;
    const float c = dot(oc, oc) - sphere.radius * sphere.radius;
    if (c <= 0.0f) {
        out_t = 0.0f;
        return true;
    }
    const float b = dot(oc, ray.direction);
    if (b > 0.0f) {
        return false;
    }
    const float disc = b * b - c;
    if (disc < 0.0f) {
        return false;
    }
    out_t = -b - std::sqrt(disc);
    return out_t >= 0.0f;
}

// Analytical ray-capsule intersection: exact minimum hit across finite cylinder + two caps.
// Requires normalized ray.direction.
inline bool intersect_ray_capsule(const Ray& ray, const Capsule& cap, float& out_t) noexcept {
    const vec3 ab = cap.b - cap.a;
    const float ab_len_sq = dot(ab, ab);
    if (ab_len_sq <= kEpsilon * kEpsilon) {
        return intersect_ray_sphere(ray, Sphere{cap.a, cap.radius}, out_t);
    }

    const vec3 ao = ray.origin - cap.a;
    const float proj_origin = clamp(dot(ao, ab) / ab_len_sq, 0.0f, 1.0f);
    const vec3 closest_origin = cap.a + ab * proj_origin;
    if (distance_sq(ray.origin, closest_origin) <= cap.radius * cap.radius) {
        out_t = 0.0f;
        return true;
    }

    const float inv_ab_len = 1.0f / std::sqrt(ab_len_sq);
    const vec3 axis = ab * inv_ab_len;
    const vec3 d_perp = ray.direction - axis * dot(ray.direction, axis);
    const vec3 ao_perp = ao - axis * dot(ao, axis);

    const float a_coeff = dot(d_perp, d_perp);
    const float b_coeff = dot(d_perp, ao_perp);
    const float c_coeff = dot(ao_perp, ao_perp) - cap.radius * cap.radius;

    bool hit = false;
    float best_t = std::numeric_limits<float>::max();

    if (a_coeff > kEpsilon) {
        const float disc = b_coeff * b_coeff - a_coeff * c_coeff;
        if (disc >= 0.0f) {
            const float t_cyl = (-b_coeff - std::sqrt(disc)) / a_coeff;
            if (t_cyl >= 0.0f) {
                const vec3 hit_pos = ray.at(t_cyl);
                const float axial = dot(hit_pos - cap.a, ab);
                if (axial >= 0.0f && axial <= ab_len_sq) {
                    best_t = t_cyl;
                    hit = true;
                }
            }
        }
    }

    float t_cap = 0.0f;
    if (intersect_ray_sphere(ray, Sphere{cap.a, cap.radius}, t_cap) && t_cap < best_t) {
        best_t = t_cap;
        hit = true;
    }
    if (intersect_ray_sphere(ray, Sphere{cap.b, cap.radius}, t_cap) && t_cap < best_t) {
        best_t = t_cap;
        hit = true;
    }

    if (hit) {
        out_t = best_t;
    }
    return hit;
}

// Slab-method ray-AABB intersection, resilient to zero-component ray directions.
inline bool intersect_ray_aabb(const Ray& ray, const AABB& box, float& out_t_min,
                               float& out_t_max) noexcept {
    float tmin = 0.0f;
    float tmax = std::numeric_limits<float>::max();

    for (std::size_t axis = 0; axis < 3; ++axis) {
        const float dir = ray.direction[axis];
        const float orig = ray.origin[axis];
        if (std::fabs(dir) <= kEpsilon) {
            if (orig < box.min[axis] || orig > box.max[axis]) {
                return false;
            }
        } else {
            const float inv_d = 1.0f / dir;
            float t1 = (box.min[axis] - orig) * inv_d;
            float t2 = (box.max[axis] - orig) * inv_d;
            if (t1 > t2) {
                std::swap(t1, t2);
            }
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) {
                return false;
            }
        }
    }

    out_t_min = tmin;
    out_t_max = tmax;
    return true;
}

// Moller-Trumbore analytical ray-triangle intersection.
inline bool intersect_ray_triangle(const Ray& ray, const vec3& v0, const vec3& v1, const vec3& v2,
                                   float& out_t, float& out_u, float& out_v,
                                   bool cull_backface = false) noexcept {
    const vec3 e1 = v1 - v0;
    const vec3 e2 = v2 - v0;
    const vec3 pvec = cross(ray.direction, e2);
    const float det = dot(e1, pvec);

    if (cull_backface) {
        if (det < kEpsilon) {
            return false;
        }
    } else if (std::fabs(det) < kEpsilon) {
        return false;
    }

    const float inv_det = 1.0f / det;
    const vec3 tvec = ray.origin - v0;
    const float u = dot(tvec, pvec) * inv_det;
    if (u < 0.0f || u > 1.0f) {
        return false;
    }

    const vec3 qvec = cross(tvec, e1);
    const float v = dot(ray.direction, qvec) * inv_det;
    if (v < 0.0f || (u + v) > 1.0f) {
        return false;
    }

    const float t = dot(e2, qvec) * inv_det;
    if (t < 0.0f) {
        return false;
    }

    out_t = t;
    out_u = u;
    out_v = v;
    return true;
}

// IEC 61966-2-1 exact piecewise sRGB <-> linear transfer functions.
inline float srgb_to_linear(float c) noexcept {
    const float s = saturate(c);
    return s <= 0.04045f ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
}

inline float linear_to_srgb(float c) noexcept {
    const float l = saturate(c);
    return l <= 0.0031308f ? (l * 12.92f) : (1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f);
}

inline vec3 srgb_to_linear(const vec3& c) noexcept {
    return {srgb_to_linear(c.x), srgb_to_linear(c.y), srgb_to_linear(c.z)};
}

inline vec4 srgb_to_linear(const vec4& c) noexcept {
    return {srgb_to_linear(c.x), srgb_to_linear(c.y), srgb_to_linear(c.z), c.w};
}

inline vec3 linear_to_srgb(const vec3& c) noexcept {
    return {linear_to_srgb(c.x), linear_to_srgb(c.y), linear_to_srgb(c.z)};
}

inline vec4 linear_to_srgb(const vec4& c) noexcept {
    return {linear_to_srgb(c.x), linear_to_srgb(c.y), linear_to_srgb(c.z), c.w};
}

// Rec. 709 relative luminance for linear RGB input.
constexpr float luminance(const vec3& linear_rgb) noexcept {
    return 0.2126f * linear_rgb.x + 0.7152f * linear_rgb.y + 0.0722f * linear_rgb.z;
}

// Narkowicz ACES filmic tone-mapping approximation for linear HDR RGB.
inline vec3 aces_tonemap_approx(const vec3& hdr) noexcept {
    constexpr float kA = 2.51f;
    constexpr float kB = 0.03f;
    constexpr float kC = 2.43f;
    constexpr float kD = 0.59f;
    constexpr float kE = 0.14f;
    auto map = [](float x) noexcept {
        return saturate((x * (kA * x + kB)) / (x * (kC * x + kD) + kE));
    };
    return {map(hdr.x), map(hdr.y), map(hdr.z)};
}

inline std::uint32_t pack_unorm8x4(const vec4& c) noexcept {
    const auto r = static_cast<std::uint32_t>(std::lround(saturate(c.x) * 255.0f));
    const auto g = static_cast<std::uint32_t>(std::lround(saturate(c.y) * 255.0f));
    const auto b = static_cast<std::uint32_t>(std::lround(saturate(c.z) * 255.0f));
    const auto a = static_cast<std::uint32_t>(std::lround(saturate(c.w) * 255.0f));
    return (r & 0xFFu) | ((g & 0xFFu) << 8u) | ((b & 0xFFu) << 16u) | ((a & 0xFFu) << 24u);
}

constexpr vec4 unpack_unorm8x4(std::uint32_t packed) noexcept {
    constexpr float kInv255 = 1.0f / 255.0f;
    return {
        static_cast<float>(packed & 0xFFu) * kInv255,
        static_cast<float>((packed >> 8u) & 0xFFu) * kInv255,
        static_cast<float>((packed >> 16u) & 0xFFu) * kInv255,
        static_cast<float>((packed >> 24u) & 0xFFu) * kInv255,
    };
}

// Low-discrepancy Halton radical-inverse sample in [0, 1) for TAA subpixel jitter.
inline float halton(std::uint32_t index, std::uint32_t base) noexcept {
    float result = 0.0f;
    float f = 1.0f / static_cast<float>(base);
    std::uint32_t i = index;
    while (i > 0u) {
        result += f * static_cast<float>(i % base);
        i /= base;
        f /= static_cast<float>(base);
    }
    return result;
}

inline vec2 halton_2_3(std::uint32_t frame_index, std::uint32_t sample_count = 16u) noexcept {
    const std::uint32_t wrapped = (frame_index % (sample_count == 0u ? 16u : sample_count)) + 1u;
    return {halton(wrapped, 2u), halton(wrapped, 3u)};
}

// Returns subpixel jitter in Vulkan NDC units: [-1/width, +1/width] x [-1/height, +1/height].
inline vec2 taa_jitter_ndc(std::uint32_t frame_index, std::uint32_t width, std::uint32_t height,
                           std::uint32_t sample_count = 16u) noexcept {
    if (width == 0u || height == 0u) {
        return {0.0f, 0.0f};
    }
    const vec2 h = halton_2_3(frame_index, sample_count);
    const float jx = (h.x - 0.5f) * (2.0f / static_cast<float>(width));
    const float jy = (h.y - 0.5f) * (2.0f / static_cast<float>(height));
    return {jx, jy};
}

// Applies NDC subpixel jitter to a right-handed perspective matrix where w_clip = -z_view.
// Because x_ndc = (P00 * x + P20 * z) / (-z) = (P00 * x / -z) - P20, subtracting jitter
// shifts projected NDC by +jitter_ndc.
inline mat4 apply_taa_jitter_vk(const mat4& proj, const vec2& jitter_ndc) noexcept {
    mat4 jittered = proj;
    jittered.col[2].x -= jitter_ndc.x;
    jittered.col[2].y -= jitter_ndc.y;
    return jittered;
}

// GPU std140 / std430 layout and ABI guarantees.
static_assert(sizeof(vec2) == 8 && alignof(vec2) == 8, "vec2 GPU layout mismatch");
static_assert(sizeof(vec3) == 12 && alignof(vec3) == 4, "vec3 vertex layout mismatch");
static_assert(sizeof(vec4) == 16 && alignof(vec4) == 16, "vec4 16-byte alignment mismatch");
static_assert(sizeof(quat) == 16 && alignof(quat) == 16, "quat 16-byte alignment mismatch");
static_assert(sizeof(mat3) == 36 && alignof(mat3) == 4, "mat3 layout mismatch");
static_assert(sizeof(mat3x4_std140) == 48 && alignof(mat3x4_std140) == 16,
              "mat3x4_std140 GPU layout mismatch");
static_assert(sizeof(mat4) == 64 && alignof(mat4) == 16, "mat4 GPU layout mismatch");
static_assert(offsetof(vec4, x) == 0 && offsetof(vec4, y) == 4 && offsetof(vec4, z) == 8 &&
                  offsetof(vec4, w) == 12,
              "vec4 component offsets must be contiguous");
static_assert(offsetof(mat4, col) == 0, "mat4 columns must start at offset 0");
static_assert(std::is_trivially_copyable_v<vec2> && std::is_standard_layout_v<vec2>);
static_assert(std::is_trivially_copyable_v<vec3> && std::is_standard_layout_v<vec3>);
static_assert(std::is_trivially_copyable_v<vec4> && std::is_standard_layout_v<vec4>);
static_assert(std::is_trivially_copyable_v<quat> && std::is_standard_layout_v<quat>);
static_assert(std::is_trivially_copyable_v<mat4> && std::is_standard_layout_v<mat4>);
static_assert(std::is_trivially_copyable_v<mat3x4_std140> &&
              std::is_standard_layout_v<mat3x4_std140>);
static_assert(std::is_trivially_copyable_v<Plane> && std::is_standard_layout_v<Plane>);
static_assert(std::is_trivially_copyable_v<AABB> && std::is_standard_layout_v<AABB>);
static_assert(std::is_trivially_copyable_v<Ray> && std::is_standard_layout_v<Ray>);

} // namespace aim::math
