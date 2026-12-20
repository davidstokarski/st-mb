#include "BandShape.h"

namespace stmb
{

float bandWeight (float hz, float lowHz, float highHz, Slope slope) noexcept
{
    const float steep = slope == Slope::db12 ? 2.0f : slope == Slope::db24 ? 4.0f : 8.0f;   // placeholder shape
    auto side = [steep] (float octaves) { return 1.0f / (1.0f + std::exp2 (-steep * octaves)); };
    const float lo = lowHz <= limits::freqMin ? 1.0f : side (std::log2 (hz / lowHz));
    const float hi = highHz >= limits::freqMax ? 1.0f : side (std::log2 (highHz / hz));
    return lo * hi;
}

} // namespace stmb
