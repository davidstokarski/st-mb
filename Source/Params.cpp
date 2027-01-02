#include "Params.h"

namespace stmb
{

using namespace st::params;

juce::StringArray getModeNames()    { return { "Compress", "Expand", "Compress Up", "Expand Up" }; }
juce::StringArray getChannelNames() { return { "Stereo", "Mid", "Side", "Left", "Right" }; }
juce::StringArray getSourceNames()  { return { "Band", "Custom Range", "Side Chain", "Side Chain, Custom Range" }; }
juce::StringArray getPhaseNames()   { return { "Zero Latency", "Linear Phase" }; }
juce::StringArray getSlopeNames()   { return { "12 dB/oct", "24 dB/oct", "48 dB/oct" }; }
juce::StringArray getQualityNames() { return { "Off", "2x", "4x" }; }

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    {
        auto g = std::make_unique<juce::AudioProcessorParameterGroup> ("global", "Global", " | ");
        g->addChild (makeFloat (ids::inputGain, "Input Gain", linear (-24.0f, 24.0f, 0.01f), 0.0f, dbAttributes()));
        g->addChild (makeFloat (ids::outputGain, "Output Gain", linear (-24.0f, 24.0f, 0.01f), 0.0f, dbAttributes()));
        g->addChild (makeFloat (ids::mix, "Mix", linear (0.0f, 100.0f, 0.01f), 100.0f, percentAttributes()));
        g->addChild (makeChoice (ids::phase, "Phase", getPhaseNames(), (int) Phase::zeroLatency));
        g->addChild (makeChoice (ids::slope, "Slope", getSlopeNames(), (int) Slope::db24));
        g->addChild (makeChoice (ids::quality, "Oversampling", getQualityNames(), 0));
        g->addChild (makeBool (ids::bypass, "Bypass", false));
        layout.add (std::move (g));
    }

    for (int b = 0; b < kMaxBands; ++b)
    {
        const auto n = "Band " + juce::String (b + 1) + " ";
        auto id = [b] (const char* s) { return ids::band (b, s); };
        auto g = std::make_unique<juce::AudioProcessorParameterGroup> ("band" + juce::String (b + 1), "Band " + juce::String (b + 1), " | ");
        g->addChild (makeBool (id ("used"), n + "Used", false));
        g->addChild (makeBool (id ("bypass"), n + "Bypass", false));
        g->addChild (makeBool (id ("solo"), n + "Solo", false));
        g->addChild (makeBool (id ("mute"), n + "Mute", false));
        g->addChild (makeFloat (id ("low"), n + "Low Frequency", logarithmic (limits::freqMin, limits::freqMax), 200.0f, hzAttributes()));
        g->addChild (makeFloat (id ("high"), n + "High Frequency", logarithmic (limits::freqMin, limits::freqMax), 1200.0f, hzAttributes()));
        g->addChild (makeChoice (id ("mode"), n + "Mode", getModeNames(), (int) Mode::compress));
        g->addChild (makeFloat (id ("threshold"), n + "Threshold", linear (limits::thresholdMin, limits::thresholdMax, 0.01f), -24.0f, dbAttributes()));
        g->addChild (makeFloat (id ("range"), n + "Range", linear (0.0f, limits::rangeMax, 0.01f), 12.0f, dbAttributes()));
        g->addChild (makeFloat (id ("ratio"), n + "Ratio", skewed (1.0f, 100.0f, 6.0f, 0.01f), 4.0f, ratioAttributes()));
        g->addChild (makeFloat (id ("knee"), n + "Knee", linear (0.0f, 36.0f, 0.01f), 6.0f, dbAttributes()));
        g->addChild (makeFloat (id ("attack"), n + "Attack", skewed (0.05f, 250.0f, 10.0f, 0.001f), 10.0f, msAttributes()));
        g->addChild (makeFloat (id ("release"), n + "Release", skewed (limits::releaseMin, 2500.0f, 150.0f, 0.01f), 120.0f, msAttributes()));
        g->addChild (makeBool (id ("auto_release"), n + "Auto Release", false));
        g->addChild (makeFloat (id ("lookahead"), n + "Lookahead", linear (0.0f, limits::lookaheadMaxMs, 0.01f), 0.0f, msAttributes()));
        g->addChild (makeFloat (id ("gain"), n + "Gain", linear (-limits::gainMax, limits::gainMax, 0.01f), 0.0f, dbAttributes()));
        g->addChild (makeFloat (id ("link"), n + "Stereo Link", linear (0.0f, 100.0f, 0.01f), 100.0f, percentAttributes()));
        g->addChild (makeChoice (id ("chan"), n + "Channels", getChannelNames(), (int) Channels::stereo));
        g->addChild (makeChoice (id ("sc_source"), n + "Listens To", getSourceNames(), (int) Source::band));
        g->addChild (makeFloat (id ("sc_low"), n + "Listen Low", logarithmic (limits::freqMin, limits::freqMax), 200.0f, hzAttributes()));
        g->addChild (makeFloat (id ("sc_high"), n + "Listen High", logarithmic (limits::freqMin, limits::freqMax), 1200.0f, hzAttributes()));
        layout.add (std::move (g));
    }

    // Added after 0.1.8. Only ever add below, with a higher hint for every release. A session from before doesn't have them: their
    // defaults are its sound.
    for (int b = 0; b < kMaxBands; ++b)
        layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { ids::band (b, "release_fast"), 2 }, "Band " + juce::String (b + 1) + " Release Below 5 ms",
                                                                 logarithmic (0.1f, limits::releaseMin), limits::releaseMin, msAttributes()));
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids::delta, 2 }, "Delta", false));
    return layout;
}

juce::Colour bandColour (int band)
{
    static const int order[] = { 6, 1, 4, 0, 7, 3, 5, 2 };   // as ST EQ
    return st::Theme::get().seriesColour (order[((band % 8) + 8) % 8]);
}

} // namespace stmb
