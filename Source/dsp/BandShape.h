#pragma once
#include "../Params.h"

namespace stmb
{

/** How much of a band's gain (in dB) applies at `hz`: 1 inside the band, 0.5 at its edges, 0 far outside. The display draws
    with it: shown gain at hz = sum over bands of (gain + gain change) * bandWeight. Follows what the DSP really does (tests
    compare them). low <= limits::freqMin / high >= limits::freqMax: that side is open. Any thread. */
float bandWeight (float hz, float lowHz, float highHz, Slope slope) noexcept;

} // namespace stmb
