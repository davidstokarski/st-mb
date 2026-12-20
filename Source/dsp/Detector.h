#pragma once
#include "Filters.h"

namespace stmb
{

/** A band's static curve, resolved from its settings (see Engine::staticGainDb). */
struct Curve
{
    Mode mode = Mode::compress;
    float threshold = -24.0f, range = 12.0f, slope = 0.75f, knee = 6.0f;   // slope: dB of change per dB beyond the threshold

    static Curve resolve (const BandSettings&) noexcept;
    float gainDb (float levelDb) const noexcept;
    bool operator== (const Curve& o) const noexcept
    {
        using juce::exactlyEqual;
        return mode == o.mode && exactlyEqual (threshold, o.threshold) && exactlyEqual (range, o.range) && exactlyEqual (slope, o.slope) && exactlyEqual (knee, o.knee);
    }
    /** Moves the numbers towards another curve's (the mode jumps). Returns false once there. */
    bool approach (const Curve& target, float amount) noexcept;
};

/** One band's ears and hands: filters the source to the listening range, follows its level and turns it into a gain change.

      - Level: the highest peak of the last half period of the listening range's low edge (1..14 ms). A steady tone gives a
        steady level, so it lands exactly on the static curve and low notes are not distorted by their own waveform. A
        rising level is seen at once.
      - The change moves in dB: attack while the level rises, release while it falls (for every mode), each the time to
        cover 63 % of the way. The range limits the goal, not the movement, so release starts without a hang.
      - Auto release: a quick stage (0.35 x release) recovers from short peaks, a slow one (3 x) that only sinks in after
        sustained change holds on. The same idea, with the same times, as ST Comp's.

    Audio thread only. */
class Detector
{
public:
    void prepare (double sampleRate) noexcept { fs = sampleRate; reset(); }
    void reset() noexcept;
    void setSettings (const BandSettings&, int filterOrder, bool snap) noexcept;

    /** `input`: the source as L/R pairs. Writes the gain change per lane (dB) and the level (dB); n <= 64. */
    void process (const Vec2* input, int n, float* gain0, float* gain1, float* levelDb) noexcept;

    /** Attack and release as the filter coefficient per sample. */
    static double coefficient (double ms, double sampleRate) noexcept { return ms <= 0.0 ? 1.0 : 1.0 - std::exp (-1000.0 / (ms * sampleRate)); }

private:
    double fs = 48000.0;
    BandSettings settings;
    Curve curve, curveTarget;
    bool curveMoving = false;
    int order = 4;

    // listening range
    float low = 200.0f, high = 1200.0f, lowTarget = 200.0f, highTarget = 1200.0f, level = 1.0f;
    bool hasLow = true, hasHigh = true;
    std::array<SectionState, 4> state;
    std::array<SectionCoeffs, 4> coeffs;
    double damping[2] {};
    void designFilters() noexcept;

    // peak of the last half period: 8 blocks of peaks plus the running one
    std::array<std::array<float, 8>, 2> blocks {};
    float running[2] {}, held[2] {};
    int blockIndex = 0, blockCount = 0, blockLength = 64;

    // movement
    double attack = 1.0, release = 1.0, fastRelease = 1.0, slowAttack = 1.0, slowRelease = 1.0, softAttack = 1.0;
    double gain[2] {}, slow[2] {}, heard[2] {};
    int softSamples = 0;                        // after a switch: attacks are not quicker than 4 ms, so switching can't click
    float lastPeak[2] { -1.0f, -1.0f }, lastDb[2] {}, lastTarget[2] {};
};

} // namespace stmb
