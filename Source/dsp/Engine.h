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
};

struct EngineSettings
{
    std::array<BandSettings, kMaxBands> bands;
    float inputDb = 0.0f, outputDb = 0.0f, mix = 1.0f;   // mix 0..1
    int slope = (int) Slope::db24;
    bool bypass = false;
};

/** ST MB's whole signal path, independent of AudioProcessor (offline testable).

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

    /** Processes `main` in place (n <= maxBlockSize). `sidechain` may be null or have 0 channels (then the side-chain
        sources hear silence). */
    void process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept;

    /** Static transfer of a band: gain change (dB; range included, band gain not) at a steady detector level. Any thread. */
    static float staticGainDb (float levelDb, const BandSettings&) noexcept;

    /** Meters per band, written by the audio thread, read by any thread. */
    struct BandMeter
    {
        std::atomic<float> gainChangeDb { 0.0f };   // strongest change of the last chunk: < 0 down, > 0 up
        std::atomic<float> levelDb { -120.0f };     // what the band's detector hears
    };
    std::array<BandMeter, kMaxBands> meters;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    JUCE_DECLARE_NON_COPYABLE (Engine)
};

} // namespace stmb
