// The sound of 0.1.8, block for block: sessions as that version saved them (bands anywhere, every mode, channel choice and source,
// both phases, every slope and oversampling, and its factory presets), played with parameters that move on the way.
//   StMbPluginTests --only "sound of 0.1.8"      compares with SoundOf018.h
// That table was printed by 0.1.8 itself, by this file with ST_MB_RECORD_SOUND set. Never print it with newer code.
#include "Harness.h"
#include "SoundOf018.h"

using namespace stmb;
using test::check;

namespace
{
#if JUCE_MAC && JUCE_ARM && ! JUCE_DEBUG
constexpr bool sameArithmetic = true;
#else
constexpr bool sameArithmetic = false;
#endif

constexpr int kSettings = 180, kPresets = 26, kBlocks = 48, kBlocksPerHash = 8, kHashes = kBlocks / kBlocksPerHash;

/** The parameters of 0.1.8. */
const juce::StringArray& releasedGlobals()
{
    static const juce::StringArray a { "in_gain", "out_gain", "mix", "phase_mode", "slope", "oversampling", "bypass" };
    return a;
}
const juce::StringArray& releasedSuffixes()
{
    static const juce::StringArray a { "used", "bypass", "solo", "mute", "low", "high", "mode", "threshold", "range", "ratio", "knee",
                                       "attack", "release", "auto_release", "lookahead", "gain", "link", "chan", "sc_source", "sc_low", "sc_high" };
    return a;
}

/** A session that knows nothing newer than 0.1.8. */
juce::MemoryBlock sessionOf (const std::map<juce::String, float>& values)
{
    juce::XmlElement root ("STPluginState");
    root.setAttribute ("version", "0.1.8");
    auto* state = root.createNewChildElement ("STATE");
    for (auto& [id, v] : values)
    {
        auto* x = state->createNewChildElement ("PARAM");
        x->setAttribute ("id", id);
        x->setAttribute ("value", v);
    }
    juce::MemoryBlock mb;
    juce::AudioProcessor::copyXmlToBinary (root, mb);
    return mb;
}

struct Spec { juce::String name; juce::MemoryBlock session; int seed = 0, channels = 2; bool sideChain = false, moves = false; double rate = 48000.0; };

Spec specFor (StMbProcessor& p, int i)
{
    juce::Random r (700 + i);
    std::map<juce::String, float> v;
    auto add = [&] (const juce::String& id, float position) { v[id] = p.param (id).convertFrom0to1 (position); };
    Spec s;
    s.seed = i;
    s.channels = i % 11 == 10 ? 1 : 2;
    s.sideChain = i % 3 == 0;
    s.moves = i % 2 == 0;
    s.rate = i % 7 == 6 ? 96000.0 : i % 7 == 5 ? 44100.0 : 48000.0;
    if (i >= kSettings)
    {
        // the factory presets as 0.1.8 would have saved them: their own values over its defaults
        const auto& preset = p.presets.getPresets()[(size_t) (i - kSettings)];
        for (auto& id : releasedGlobals()) v[id] = p.param (id).convertFrom0to1 (p.param (id).getDefaultValue());
        for (int b = 0; b < kMaxBands; ++b)
            for (auto& suffix : releasedSuffixes()) { const auto id = ids::band (b, suffix); v[id] = p.param (id).convertFrom0to1 (p.param (id).getDefaultValue()); }
        for (auto child : preset.state) if (v.count (child["id"].toString()) > 0) v[child["id"].toString()] = (float) child["value"];
        s.name = preset.name;
    }
    else
    {
        for (auto& id : releasedGlobals()) add (id, r.nextFloat());
        add ("bypass", 0.0f);
        add ("mix", i % 3 == 1 ? r.nextFloat() : 1.0f);
        add ("in_gain", 0.5f + 0.1f * r.nextFloat());
        add ("out_gain", 0.45f + 0.1f * r.nextFloat());
        v["phase_mode"] = (float) (i % 2);
        v["oversampling"] = (float) ((i / 2) % 3);
        v["slope"] = (float) ((i / 6) % 3);
        const int bands = 1 + r.nextInt (i % 5 == 4 ? 8 : 4);
        for (int b = 0; b < kMaxBands; ++b)
        {
            for (auto& suffix : releasedSuffixes()) add (ids::band (b, suffix), r.nextFloat());
            auto band = [&] (const char* suffix, float position) { add (ids::band (b, suffix), position); };
            band ("used", b < bands ? 1.0f : 0.0f);
            band ("bypass", r.nextInt (9) == 0 ? 1.0f : 0.0f);
            band ("solo", r.nextInt (12) == 0 ? 1.0f : 0.0f);
            band ("mute", r.nextInt (12) == 0 ? 1.0f : 0.0f);
            band ("threshold", 0.2f + 0.5f * r.nextFloat());
            band ("release", 0.5f * r.nextFloat());
            band ("link", r.nextBool() ? 1.0f : r.nextFloat());
            const float from = ((float) b + 0.4f * r.nextFloat()) / (float) bands;
            band ("low", b == 0 && r.nextBool() ? 0.0f : juce::jmin (0.9f, from));
            band ("high", r.nextInt (4) == 0 ? 1.0f : juce::jmin (1.0f, from + 0.05f + 0.9f * r.nextFloat() / (float) bands));
            if (i % 3 != 0) v[ids::band (b, "sc_source")] = (float) r.nextInt (2);
        }
        s.name = "setting " + juce::String (i);
    }
    s.session = sessionOf (v);
    return s;
}

struct Rendered { int latency = 0; double levelDb = 0.0; std::array<juce::uint32, kHashes> hashes {}; };

Rendered play (const Spec& spec)
{
    StMbProcessor p;
    juce::AudioProcessor::BusesLayout layout;
    const auto set = spec.channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
    layout.inputBuses.add (set);
    layout.inputBuses.add (spec.sideChain ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled());
    layout.outputBuses.add (set);
    p.setBusesLayout (layout);
    const int block = 256;
    p.setRateAndBufferSizeDetails (spec.rate, block);
    p.setNonRealtime (true);              // (linear phase has its filters in place, not a few ms later)
    p.setStateInformation (spec.session.getData(), (int) spec.session.getSize());
    p.prepareToPlay (spec.rate, block);
    p.applyPendingChanges();

    Rendered out;
    out.latency = p.getLatencySamples();
    juce::AudioBuffer<float> buf (p.getTotalNumInputChannels(), block);
    juce::MidiBuffer midi;
    juce::Random r (spec.seed);
    double sum = 0.0;
    juce::uint32 h = 2166136261u;
    for (int b = 0; b < kBlocks; ++b)
    {
        auto move = [&] (const juce::String& id, float position) { p.param (id).setValueNotifyingHost (position); };
        if (spec.moves)
        {
            if (b % 5 == 2) { move ("b1_threshold", 0.3f + 0.01f * (float) b); move ("b2_gain", 0.4f + 0.004f * (float) b); }
            if (b % 7 == 3) { move ("b1_low", 0.008f * (float) b); move ("b1_high", 0.4f + 0.01f * (float) b); }
            if (b == 9)  move ("mix", 0.7f);
            if (b == 11) move ("slope", 1.0f);
            if (b == 13) move ("b1_chan", 0.25f);
            if (b == 15) move ("b1_release", 0.0f);
            if (b == 18) { move ("b2_solo", 1.0f); move ("b2_used", 1.0f); }
            if (b == 22) move ("b2_solo", 0.0f);
            if (b == 24) move ("b1_mute", 1.0f);
            if (b == 27) { move ("b1_mute", 0.0f); move ("b1_auto_release", 1.0f); }
            if (b == 30) move ("b3_used", 1.0f);
            if (b == 33) move ("out_gain", 0.55f);
            if (b == 35) move ("bypass", 1.0f);
            if (b == 37) move ("bypass", 0.0f);
            if (b == 40) move ("b1_mode", 1.0f);
            if (b == 43) move ("b2_bypass", 1.0f);
        }
        const float main = ((b / 6) & 1) != 0 ? 0.06f : 1.0f, key = b % 5 < 2 ? 1.0f : 0.03f;
        for (int i = 0; i < block; ++i)
        {
            const float tone = 0.4f * std::sin (0.021f * (float) (b * block + i));
            for (int c = 0; c < buf.getNumChannels(); ++c)
                buf.setSample (c, i, c >= spec.channels ? key * (r.nextFloat() - 0.5f) : main * (c == 0 ? 1.0f : 0.6f) * (r.nextFloat() - 0.5f + tone));
        }
        p.processBlock (buf, midi);
        for (int c = 0; c < spec.channels; ++c)
        {
            const auto* bytes = reinterpret_cast<const juce::uint8*> (buf.getReadPointer (c));
            for (size_t i = 0; i < (size_t) block * sizeof (float); ++i) h = (h ^ bytes[i]) * 16777619u;
            for (int i = 0; i < block; ++i) sum += (double) buf.getSample (c, i) * buf.getSample (c, i);
        }
        if (b % kBlocksPerHash == kBlocksPerHash - 1) out.hashes[(size_t) (b / kBlocksPerHash)] = h;
    }
    out.levelDb = 10.0 * std::log10 (juce::jmax (1.0e-12, sum / (double) (kBlocks * block * spec.channels)));
    return out;
}
}

static test::Suite releasedSound ("sound of 0.1.8", []
{
    StMbProcessor p;
    if (juce::SystemStats::getEnvironmentVariable ("ST_MB_RECORD_SOUND", {}).isNotEmpty())
    {
        for (int i = 0; i < kSettings + kPresets; ++i)
        {
            const auto r = play (specFor (p, i));
            std::cout << "    { " << r.latency << ", " << juce::String (r.levelDb, 3) << ", {";
            for (size_t k = 0; k < kHashes; ++k) std::cout << (k > 0 ? "," : "") << " 0x" << juce::String::toHexString ((int) r.hashes[k]).paddedLeft ('0', 8);
            std::cout << " } },\n";
        }
        return;
    }
    check (std::size (sound018) == (size_t) (kSettings + kPresets), "the table has all " + juce::String (kSettings + kPresets) + " renders");
    int same = 0;
    for (int i = 0; i < (int) std::size (sound018); ++i)
    {
        const auto& was = sound018[i];
        const auto s = specFor (p, i);
        const auto now = play (s);
        check (now.latency == was.latency, s.name + ": latency " + juce::String (now.latency) + ", was " + juce::String (was.latency));
        int first = -1;
        for (size_t k = 0; k < kHashes && first < 0; ++k) if (now.hashes[k] != was.hashes[k]) first = (int) k;
        if (first < 0) ++same;
        // (other processors round differently: there it is as loud)
        const double off = now.levelDb - was.levelDb;
        check (sameArithmetic ? first < 0 : std::abs (off) < 0.2, s.name + ": the same samples as from 0.1.8 (different from block "
               + juce::String (first * kBlocksPerHash) + " on, level " + juce::String (off, 3) + " dB off)");
    }
    std::cout << "    " << same << " of " << std::size (sound018) << " renders identical to the last bit\n";
});
