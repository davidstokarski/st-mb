#pragma once
#include <st_shell/st_shell.h>

namespace stmb
{

constexpr int kMaxBands = 8;

/** Parameter IDs. Permanent: never rename them after a release (sessions and presets depend on them). */
namespace ids
{
    inline const juce::String inputGain  = "in_gain";
    inline const juce::String outputGain = "out_gain";
    inline const juce::String mix        = "mix";
    inline const juce::String phase      = "phase_mode";
    inline const juce::String slope      = "slope";
    inline const juce::String quality    = "oversampling";
    inline const juce::String bypass     = "bypass";
    inline const juce::String delta      = "delta";            // listening, not sound: presets and A/B leave it alone

    // Per band: "b<n>_<suffix>", n = 1..8
    inline const juce::StringArray bandSuffixes {
        "used", "bypass", "solo", "mute", "low", "high", "mode", "threshold", "range", "ratio", "knee",
        "attack", "release", "auto_release", "lookahead", "gain", "link", "chan", "sc_source", "sc_low", "sc_high",
        "release_fast"      // after 0.1.8
    };
    inline juce::String band (int b, const juce::String& suffix) { return "b" + juce::String (b + 1) + "_" + suffix; }
}

/** Limits shared by the DSP, the UI and the tests. */
namespace limits
{
    constexpr float freqMin = 20.0f, freqMax = 20000.0f;   // a low edge at freqMin / high edge at freqMax is open (no filter there)
    constexpr float minWidth = 1.12f;                      // high / low: the narrowest band
    constexpr float thresholdMin = -60.0f, thresholdMax = 0.0f;
    constexpr float releaseMin = 5.0f;                     // where `release` ends, and release_fast goes on
    constexpr float newBandLink = 50.0f;                   // % in a new instance; the default stays 100 for sessions
    constexpr float ratioInfinite = 99.5f;                 // ratio >= this = infinity
    constexpr float rangeMax = 36.0f;
    constexpr float lookaheadMaxMs = 20.0f;
    constexpr float gainMax = 24.0f;
}

/** What a band does (`mode`). Order is permanent.
    compress: turns down what is above the threshold.   expand: turns down what is below it.
    compressUp: lifts what is below the threshold.      expandUp: lifts what is above it. */
enum class Mode { compress, expand, compressUp, expandUp };
juce::StringArray getModeNames();

/** Which part of the stereo signal a band works on (`chan`). Order is permanent. */
enum class Channels { stereo, mid, side, left, right };
juce::StringArray getChannelNames();

/** What a band listens to (`sc_source`). Order is permanent.
    band: its own range of the input.  custom: the range sc_low..sc_high of the input.
    sidechain: its own range of the side-chain input.  sidechainCustom: sc_low..sc_high of the side-chain input. */
enum class Source { band, custom, sidechain, sidechainCustom };
juce::StringArray getSourceNames();

enum class Phase { zeroLatency, linear };
juce::StringArray getPhaseNames();

enum class Slope { db12, db24, db48 };
juce::StringArray getSlopeNames();

juce::StringArray getQualityNames();       // Off, 2x, 4x

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Band colour by slot (the same order as ST EQ: orange, cyan, purple, green, yellow, indigo, magenta, blue). */
juce::Colour bandColour (int band);

} // namespace stmb
