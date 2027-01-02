#pragma once
#include "BandShape.h"

namespace stmb
{

struct BandSettings
{
    bool used = false, bypass = false, solo = false, mute = false;
    float lowHz = 200.0f, highHz = 1200.0f;
    int mode = (int) Mode::compress;
    float thresholdDb = -24.0f, rangeDb = 12.0f, ratio = 4.0f, kneeDb = 6.0f;   // ratio >= limits::ratioInfinite = infinity
    float attackMs = 10.0f, releaseMs = 120.0f;
    bool autoRelease = false;
    float lookaheadMs = 0.0f, gainDb = 0.0f;
    float link = 1.0f;                          // 0..1
    int channels = (int) Channels::stereo;
    int source = (int) Source::band;
    float scLowHz = 200.0f, scHighHz = 1200.0f;

    ST_EQUAL_IF_ALL_MEMBERS_ARE (BandSettings)
};

struct EngineSettings
{
    std::array<BandSettings, kMaxBands> bands;
    float inputDb = 0.0f, outputDb = 0.0f, mix = 1.0f;   // mix 0..1
    int slope = (int) Slope::db24;
    bool delta = false;                                  // output what the bands' dynamics take away (or, turned over, add)
    bool bypass = false;

    ST_EQUAL_IF_ALL_MEMBERS_ARE (EngineSettings)
};

/** ST MB's whole signal path, independent of AudioProcessor (offline testable).

    input gain -> lookahead delay -> bands -> mix -> Delta -> solo / mute -> output gain -> bypass. Every band has a Detector that
    hears the input (or the side chain) and writes its gain change into a short history; the audio reads it with the delay
    that makes the band's lookahead right.
      - Zero Latency: each band is a pair of shelves in series (BandShelves), so nothing is split and nothing is added up.
      - Linear Phase: LinearSplitter cuts the bands' ranges out, and output = delayed input + sum of (gain - 1) * range.
    With oversampling only the *change* of the signal goes through the resamplers; the signal itself is just delayed. The
    factor is held back where the rate would pass 400 kHz (4x works as 2x at 176.4 and 192 kHz).

    Delta is mix * (input - bands without their fixed Gain), and has no output gain. It runs beside the sound while it is on,
    with filters of its own; while it is off everything is as if it weren't there.

    Bands sit anywhere in the spectrum, with or without gaps; what no band covers passes untouched. With no band used (or
    all gains at 0 dB) the output equals the delayed input.

    prepare() / setConfiguration() on the message thread (they may allocate); setSettings() / process() on the audio thread
    (no allocation, no locks), in chunks of <= maxBlockSize. */
class Engine
{
public:
    Engine();
    ~Engine();

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset() noexcept;

    /** Phase mode and oversampling (0 = off, 1 = 2x, 2 = 4x). Re-prepares: message thread, processing suspended. */
    void setConfiguration (Phase phase, int quality);
    Phase getPhase() const noexcept;
    int getQuality() const noexcept;

    /** The latency (samples at the prepared rate) of a configuration with these settings. Lookahead adds the largest
        lookahead of the used, not bypassed bands. Any thread. */
    int latencyFor (Phase phase, int quality, const EngineSettings&) const noexcept;
    int getLatencySamples() const noexcept;

    void setSettings (const EngineSettings&) noexcept;

    /** Audio thread: false while nothing of this band can be heard any more, so its settings don't matter (except `used`). */
    bool isBandBusy (int band) const noexcept;

    /** While the host renders offline, Linear Phase designs its filters inside process() (may lock and allocate), so a
        bounce has every edge movement in its place. Live (the default) they follow a few ms later from a worker thread. */
    void setOffline (bool shouldBeOffline) noexcept;

    /** Processes `main` in place (n <= maxBlockSize). `sidechain` may be null or have 0 channels (then the side-chain
        sources hear silence). */
    void process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept;

    /** Static transfer of a band: gain change (dB; range included, band gain not) at a steady detector level. Any thread. */
    static float staticGainDb (float levelDb, const BandSettings&) noexcept;

    /** Meters per band, written by the audio thread, read by any thread. */
    struct BandMeter
    {
        std::atomic<float> gainChangeDb { 0.0f };   // strongest change of the last chunk: < 0 down, > 0 up; 0 while the band or everything is bypassed
        std::atomic<float> levelDb { -120.0f };     // what the band's detector hears
    };
    std::array<BandMeter, kMaxBands> meters;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    JUCE_DECLARE_NON_COPYABLE (Engine)
};

} // namespace stmb
