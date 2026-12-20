#pragma once
#include "../Params.h"

namespace stmb
{

/** How much of a band's gain (in dB) applies at `hz`: 1 inside the band, 0.5 at its edges, 0 far outside. The display draws
    with it: shown gain at hz = sum over bands of (gain + gain change) * bandWeight. Follows what the DSP really does (tests
    compare them). low <= limits::freqMin / high >= limits::freqMax: that side is open. Any thread.

    Cheap (a few multiplications). It is the shape for moderate gains; with more than about 18 dB the real slopes lean
    outwards a little (a slope of 24 dB/oct can't change the level faster than that): bandGainDb has the exact value. */
float bandWeight (float hz, float lowHz, float highHz, Slope slope) noexcept;

/** Exactly what a band does at `hz` (dB) when its total gain (gain + gain change) is gainDb. Any thread. */
float bandGainDb (float hz, float lowHz, float highHz, Slope slope, float gainDb, Phase phase = Phase::zeroLatency) noexcept;

/** Filter order of an edge: 2, 4 or 8 (the slope / 6 dB). */
constexpr int slopeOrder (Slope s) noexcept { return s == Slope::db12 ? 2 : s == Slope::db24 ? 4 : 8; }
constexpr bool isOpenLow (float lowHz) noexcept   { return lowHz <= limits::freqMin * 1.0005f; }
constexpr bool isOpenHigh (float highHz) noexcept { return highHz >= limits::freqMax * 0.9995f; }

} // namespace stmb
