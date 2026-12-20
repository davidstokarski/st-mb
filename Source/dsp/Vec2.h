#pragma once
#include <st_shell/st_shell.h>

namespace stmb
{

/** Two doubles processed together: the left and the right channel (or mid and side) of one filter. Doubles because the
    filters run down to 20 Hz at up to 384 kHz, where float state loses the bass. pair (a) is a in both lanes, pair (a, b)
    one each; v[0] and v[1] read them. */
using Vec2 = st::dsp::Double2;
using st::dsp::pair;

#if ! (defined (__clang__) || defined (__GNUC__))     // those compilers spread a number over both lanes by themselves
inline Vec2 operator* (double a, Vec2 b) noexcept { return pair (a) * b; }
inline Vec2 operator+ (double a, Vec2 b) noexcept { return pair (a) + b; }
inline Vec2 operator- (double a, Vec2 b) noexcept { return pair (a) - b; }
inline Vec2 operator+ (Vec2 a, double b) noexcept { return a + pair (b); }
inline Vec2 operator- (Vec2 a, double b) noexcept { return a - pair (b); }
#endif

/** One lane of a in both. */
#if defined (__clang__)
inline Vec2 firstOf (Vec2 a) noexcept { return __builtin_shufflevector (a, a, 0, 0); }
inline Vec2 secondOf (Vec2 a) noexcept { return __builtin_shufflevector (a, a, 1, 1); }
#elif defined (ST_SIMD_SSE2)
inline Vec2 firstOf (Vec2 a) noexcept { return _mm_unpacklo_pd (a.v, a.v); }
inline Vec2 secondOf (Vec2 a) noexcept { return _mm_unpackhi_pd (a.v, a.v); }
#else
inline Vec2 firstOf (Vec2 a) noexcept { return pair (a[0]); }
inline Vec2 secondOf (Vec2 a) noexcept { return pair (a[1]); }
#endif

inline Vec2 root (Vec2 a) noexcept { return pair (std::sqrt (a[0]), std::sqrt (a[1])); }
inline Vec2 least (Vec2 a, double b) noexcept { return pair (std::min (a[0], b), std::min (a[1], b)); }
inline Vec2 midSide (Vec2 a) noexcept { return pair (0.5 * (a[0] + a[1]), 0.5 * (a[0] - a[1])); }
inline Vec2 leftRight (Vec2 a) noexcept { return pair (a[0] + a[1], a[0] - a[1]); }

} // namespace stmb
