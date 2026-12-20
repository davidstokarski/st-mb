#include "BandShape.h"

namespace stmb
{

namespace
{
    /** r^(2 * order) for order 2, 4, 8, by squaring. */
    template <typename F> inline F powered (F r, Slope slope) noexcept
    {
        r *= r;  r *= r;                          // ^4
        if (slope != Slope::db12) r *= r;         // ^8
        if (slope == Slope::db48) r *= r;         // ^16
        return r;
    }

    /** The share of a high shelf's gain (dB) that applies at `ratio` = hz / edge, for small gains. */
    inline float edgeShare (float hz, float edge, Slope slope) noexcept
    {
        if (hz < edge) { const float x = powered (hz / edge, slope); return x / (1.0f + x); }
        return 1.0f / (1.0f + powered (edge / hz, slope));
    }

    /** dB of a Butterworth-style high shelf with gain g (linear) and gdb (the same in dB). */
    inline double shelfDb (double hz, double edge, Slope slope, double g, double gdb) noexcept
    {
        // |H|^2 = g (g x + 1) / (x + g),  x = (hz / edge)^(2 order)
        if (hz < edge) { const double x = powered (hz / edge, slope); return 0.5 * gdb + 10.0 * std::log10 ((g * x + 1.0) / (x + g)); }
        const double y = powered (edge / hz, slope);
        return 0.5 * gdb + 10.0 * std::log10 ((g + y) / (1.0 + g * y));
    }
}

float bandWeight (float hz, float lowHz, float highHz, Slope slope) noexcept
{
    // The band is a shelf up at the low edge and a shelf down at the high edge, so the shares subtract: bands that share
    // an edge add up to exactly 1 through it.
    const float lo = isOpenLow (lowHz) ? 1.0f : edgeShare (hz, lowHz, slope);
    const float hi = isOpenHigh (highHz) ? 0.0f : edgeShare (hz, highHz, slope);
    return juce::jmax (0.0f, lo - hi);
}

float bandGainDb (float hz, float lowHz, float highHz, Slope slope, float gainDb, Phase phase) noexcept
{
    if (std::abs (gainDb) < 1.0e-4f) return 0.0f;
    const double gdb = gainDb, g = std::pow (10.0, gdb / 20.0);
    if (phase == Phase::linear)
        return (float) (20.0 * std::log10 (juce::jmax (1.0e-6, 1.0 + (g - 1.0) * (double) bandWeight (hz, lowHz, highHz, slope))));
    const double lo = isOpenLow (lowHz) ? gdb : shelfDb (hz, lowHz, slope, g, gdb);
    const double hi = isOpenHigh (highHz) ? 0.0 : shelfDb (hz, highHz, slope, g, gdb);
    return (float) (lo - hi);
}

} // namespace stmb
