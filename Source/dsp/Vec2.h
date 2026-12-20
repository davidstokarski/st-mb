#pragma once
#include <algorithm>
#include <cmath>

#if ! (defined (__clang__) || defined (__GNUC__))
 #if defined (_M_X64) || defined (_M_AMD64)
  #include <emmintrin.h>
  #define STMB_VEC2_SSE2 1
 #endif
#endif

namespace stmb
{

/** Two doubles processed together: the left and the right channel (or mid and side) of one filter. Doubles because the
    filters run down to 20 Hz at up to 384 kHz, where float state loses the bass. */
struct Vec2
{
   #if defined (__clang__) || defined (__GNUC__)
    typedef double Native __attribute__ ((vector_size (16)));
    Native v;
    static Vec2 make (double a, double b) noexcept { return { Native { a, b } }; }
    double operator[] (int i) const noexcept { return v[i]; }
   #elif defined (STMB_VEC2_SSE2)
    using Native = __m128d;
    Native v;
    static Vec2 make (double a, double b) noexcept { return { _mm_set_pd (b, a) }; }
    double operator[] (int i) const noexcept { alignas (16) double t[2]; _mm_store_pd (t, v); return t[i]; }
   #else
    struct Native { double d[2]; };
    Native v;
    static Vec2 make (double a, double b) noexcept { return { { { a, b } } }; }
    double operator[] (int i) const noexcept { return v.d[i]; }
   #endif
    static Vec2 all (double a) noexcept { return make (a, a); }
};

#if defined (__clang__) || defined (__GNUC__)
inline Vec2 operator+ (Vec2 a, Vec2 b) noexcept { return { a.v + b.v }; }
inline Vec2 operator- (Vec2 a, Vec2 b) noexcept { return { a.v - b.v }; }
inline Vec2 operator* (Vec2 a, Vec2 b) noexcept { return { a.v * b.v }; }
inline Vec2 operator/ (Vec2 a, Vec2 b) noexcept { return { a.v / b.v }; }
#elif defined (STMB_VEC2_SSE2)
inline Vec2 operator+ (Vec2 a, Vec2 b) noexcept { return { _mm_add_pd (a.v, b.v) }; }
inline Vec2 operator- (Vec2 a, Vec2 b) noexcept { return { _mm_sub_pd (a.v, b.v) }; }
inline Vec2 operator* (Vec2 a, Vec2 b) noexcept { return { _mm_mul_pd (a.v, b.v) }; }
inline Vec2 operator/ (Vec2 a, Vec2 b) noexcept { return { _mm_div_pd (a.v, b.v) }; }
#else
inline Vec2 operator+ (Vec2 a, Vec2 b) noexcept { return Vec2::make (a[0] + b[0], a[1] + b[1]); }
inline Vec2 operator- (Vec2 a, Vec2 b) noexcept { return Vec2::make (a[0] - b[0], a[1] - b[1]); }
inline Vec2 operator* (Vec2 a, Vec2 b) noexcept { return Vec2::make (a[0] * b[0], a[1] * b[1]); }
inline Vec2 operator/ (Vec2 a, Vec2 b) noexcept { return Vec2::make (a[0] / b[0], a[1] / b[1]); }
#endif
inline Vec2& operator+= (Vec2& a, Vec2 b) noexcept { a = a + b; return a; }
inline Vec2 operator* (double a, Vec2 b) noexcept { return Vec2::all (a) * b; }
inline Vec2 operator+ (double a, Vec2 b) noexcept { return Vec2::all (a) + b; }
inline Vec2 operator- (double a, Vec2 b) noexcept { return Vec2::all (a) - b; }
inline Vec2 operator+ (Vec2 a, double b) noexcept { return a + Vec2::all (b); }
inline Vec2 operator- (Vec2 a, double b) noexcept { return a - Vec2::all (b); }
inline Vec2 root (Vec2 a) noexcept { return Vec2::make (std::sqrt (a[0]), std::sqrt (a[1])); }
inline Vec2 least (Vec2 a, double b) noexcept { return Vec2::make (std::min (a[0], b), std::min (a[1], b)); }
inline Vec2 midSide (Vec2 a) noexcept { return Vec2::make (0.5 * (a[0] + a[1]), 0.5 * (a[0] - a[1])); }
inline Vec2 leftRight (Vec2 a) noexcept { return Vec2::make (a[0] + a[1], a[0] - a[1]); }

} // namespace stmb
