// The whole processor, as a host sees it: layouts, block sizes, rates, latency, state, presets, A / B, undo, broken input,
// automation and session changes while it plays, two instances, the multiview module. How a band sounds is tested in Dsp*.cpp.
#include "Harness.h"
#include "FrozenParameters.h"
#include <ui/Strip.h>
#include <st_shell/testing/st_cards.h>
#include <st_shell/testing/st_gestures.h>
#include <atomic>
#include <thread>

#if JUCE_MAC
#include <pthread.h>
/** The system allocator calls this for every allocation and release, if it is set. */
extern "C" void (*malloc_logger) (uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t);
#endif

using namespace stmb;
using test::check;
using test::set;
using test::setBand;

namespace
{
using Audio = juce::AudioBuffer<float>;

juce::String num (double v, int decimals = 2) { return juce::String (v, decimals); }
float raw (StMbProcessor& p, const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }

/** Test sound that does not depend on block sizes: drum-like hits over tones and a noise floor, about -18 dBFS RMS. */
struct Sound
{
    explicit Sound (int seed = 1) : rng (seed) {}
    juce::Random rng;
    juce::int64 clock = 0;
    float low = 0.0f;

    void fill (Audio& b, int channels, double fs, float level = 1.0f)
    {
        for (int i = 0; i < b.getNumSamples(); ++i, ++clock)
        {
            const double t = (double) clock / fs, beat = std::fmod (t, 0.25);
            auto sine = [t] (double hz) { return (float) std::sin (juce::MathConstants<double>::twoPi * std::fmod (hz * t, 1.0)); };
            const float white = rng.nextFloat() * 2.0f - 1.0f;
            low += 0.05f * (white - low);
            const float hit = (float) std::exp (-beat / 0.04);
            const float v = 0.10f * sine (80.0) + 0.13f * sine (350.0) + 0.03f * sine (2500.0) + 0.02f * sine (8000.0)
                          + hit * (0.22f * white + 0.25f * sine (60.0)) + 0.1f * low;
            for (int c = 0; c < channels; ++c) b.setSample (c, i, level * v * (c == 0 ? 1.0f : 0.8f) + (c == 1 ? 0.02f * low : 0.0f));
        }
    }
};

/** Calls the processor the way JUCE's plug-in wrappers do: under the callback lock, silence while suspended. */
void hostBlock (StMbProcessor& p, Audio& b, bool bypassed = false)
{
    juce::MidiBuffer midi;
    const juce::ScopedLock sl (p.getCallbackLock());
    if (p.isSuspended()) b.clear();
    else if (bypassed) p.processBlockBypassed (b, midi);
    else p.processBlock (b, midi);
}

struct Result { bool finite = true; float peak = 0.0f; double sum = 0.0; juce::int64 count = 0;
                float rmsDb() const { return juce::Decibels::gainToDecibels ((float) std::sqrt (sum / (double) juce::jmax ((juce::int64) 1, count)), -200.0f); } };

void measure (Result& r, const Audio& b, int channels)
{
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float v = b.getSample (c, i);
            if (! std::isfinite (v)) { r.finite = false; continue; }
            r.peak = juce::jmax (r.peak, std::abs (v));
            r.sum += (double) v * v;
            ++r.count;
        }
}

int channelsOf (StMbProcessor& p) { return juce::jmax (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()); }

Result play (StMbProcessor& p, Sound& sound, int blocks, int blockSize = 512, float level = 1.0f)
{
    Result r;
    Audio b (channelsOf (p), blockSize);
    for (int k = 0; k < blocks; ++k)
    {
        sound.fill (b, b.getNumChannels(), p.getSampleRateOrDefault(), level);
        hostBlock (p, b);
        measure (r, b, p.getMainBusNumOutputChannels());
    }
    return r;
}

/** Position 0..1 of what a parameter means (hosts may leave a switch at 0.3: that is off). */
float position (StMbProcessor& p, int index)
{
    auto* prm = dynamic_cast<juce::RangedAudioParameter*> (p.getParameters()[index]);
    return prm != nullptr ? prm->convertTo0to1 (prm->convertFrom0to1 (prm->getValue())) : 0.0f;
}

/** The output of `samples` samples, rendered in blocks of `blockSize`. */
Audio render (StMbProcessor& p, int samples, int blockSize, int seed = 1)
{
    Sound sound (seed);
    Audio all (channelsOf (p), samples);
    sound.fill (all, all.getNumChannels(), p.getSampleRateOrDefault());
    for (int start = 0; start < samples; start += blockSize)
    {
        const int n = juce::jmin (blockSize, samples - start);
        Audio part (all.getArrayOfWritePointers(), all.getNumChannels(), start, n);
        hostBlock (p, part);
    }
    return all;
}

/** Level of the difference, relative to a (dB). */
float differenceDb (const Audio& a, const Audio& b, int channels = 2)
{
    double d = 0.0, s = 0.0;
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < a.getNumSamples(); ++i)
        {
            const double x = a.getSample (c, i), y = b.getSample (c, i);
            d += (x - y) * (x - y);
            s += x * x;
        }
    return (float) (10.0 * std::log10 ((d + 1.0e-20) / (s + 1.0e-20)));
}

std::unique_ptr<StMbProcessor> make (double fs = 48000.0, int blockSize = 512)
{
    auto p = std::make_unique<StMbProcessor>();
    p->setPlayConfigDetails (2, 2, fs, blockSize);
    p->prepareToPlay (fs, blockSize);
    return p;
}

std::unique_ptr<StMbProcessor> makeWithBuses (juce::AudioChannelSet main, juce::AudioChannelSet sideChain, double fs = 48000.0)
{
    auto p = std::make_unique<StMbProcessor>();
    juce::AudioProcessor::BusesLayout l;
    l.inputBuses.add (main);
    l.inputBuses.add (sideChain);
    l.outputBuses.add (main);
    if (! p->setBusesLayout (l)) return {};
    p->setRateAndBufferSizeDetails (fs, 512);
    p->prepareToPlay (fs, 512);
    return p;
}

/** What the host was told, against what the engine says for the parameters as they are, and what it runs with. */
bool latencyIsRight (StMbProcessor& p)
{
    const auto& e = p.getEngine();
    return p.getLatencySamples() == e.latencyFor (e.getPhase(), e.getQuality(), p.getEngineSettings());
}

void randomise (StMbProcessor& p, juce::Random& rng)
{
    for (auto* prm : p.getParameters()) prm->setValueNotifyingHost (rng.nextFloat());
}

/** Anything a person could set up: bands side by side from low to high, everything else random. */
void randomSetup (StMbProcessor& p, juce::Random& rng)
{
    randomise (p, rng);
    for (int b = 0; b < kMaxBands; ++b)
    {
        auto hz = [] (double position) { return (float) (20.0 * std::pow (1000.0, position)); };
        const double from = b / 8.0, to = (b + 1) / 8.0;
        setBand (p, b, "low", hz (from + (rng.nextBool() ? 0.0 : 0.03 * rng.nextDouble())));
        setBand (p, b, "high", hz (to - (rng.nextBool() ? 0.0 : 0.03 * rng.nextDouble())));
        setBand (p, b, "used", rng.nextInt (4) > 0 ? 1.0f : 0.0f);
        setBand (p, b, "solo", 0.0f);
    }
    set (p, ids::bypass, 0.0f);
}

juce::var property (const juce::ValueTree& t, const juce::String& id) { return t.getChildWithProperty ("id", id)["value"]; }
}

//==============================================================================
namespace
{
/** A parameter as it is now, in the words of the frozen list. */
struct Seen
{
    juce::String id, name, choices;
    float lowest = 0.0f, middle = 0.0f, highest = 0.0f, defaultValue = 0.0f;

    explicit Seen (juce::RangedAudioParameter& p) : id (p.paramID), name (p.getName (100))
    {
        if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (&p)) choices = c->choices.joinIntoString ("|");
        if (dynamic_cast<juce::AudioParameterBool*> (&p) != nullptr) choices = "off|on";
        lowest = p.convertFrom0to1 (0.0f);
        highest = p.convertFrom0to1 (1.0f);
        defaultValue = p.convertFrom0to1 (p.getDefaultValue());
        if (choices.isEmpty()) middle = p.convertFrom0to1 (0.5f);
    }
    bool is (const frozen::Row& r, const juce::String& idPrefix, const juce::String& namePrefix) const
    {
        auto same = [] (float x, float y) { return std::abs (x - y) <= 1.0e-3f * juce::jmax (1.0f, std::abs (y)); };
        return id == idPrefix + r.id && name == namePrefix + r.name && choices == r.choices && same (lowest, r.lowest) && same (middle, r.middle)
               && same (highest, r.highest) && same (defaultValue, r.defaultValue);
    }
    /** As a line of FrozenParameters.h. */
    juce::String line() const
    {
        auto code = [] (float v)
        {
            auto t = juce::String (std::abs (v) < 5.0e-5f ? 0.0f : v, 4).trimCharactersAtEnd ("0");
            return t.endsWith (".") ? t + "0f" : t + "f";
        };
        const bool band = id.startsWith ("b") && id.substring (2, 3) == "_";
        return "    { \"" + (band ? id.substring (3) : id) + "\", \"" + (band ? name.substring (7) : name) + "\", " + code (lowest) + ", " + code (middle) + ", "
               + code (highest) + ", " + code (defaultValue) + ", \"" + choices + "\" },";
    }
};
}

static test::Suite frozenParameters ("processor: frozen parameters", []
{
    StMbProcessor p;
    const auto& all = p.getParameters();
    int index = 0, hint = 1;
    auto compare = [&] (const frozen::Row& row, const juce::String& idPrefix, const juce::String& namePrefix)
    {
        auto* prm = index < all.size() ? dynamic_cast<juce::RangedAudioParameter*> (all[index++]) : nullptr;
        if (prm == nullptr) { check (false, "parameter " + idPrefix + row.id + " is missing"); return; }
        const Seen seen (*prm);
        check (seen.is (row, idPrefix, namePrefix), "parameter " + juce::String (index - 1) + " should be " + idPrefix + row.id + ", it now is " + seen.id + ":\n" + seen.line());
        check (prm->getVersionHint() == hint && prm->isAutomatable(), idPrefix + row.id + ": version hint " + juce::String (hint) + ", can be automated");
    };
    for (auto& row : frozen::global) compare (row, "", "");
    for (int b = 0; b < kMaxBands; ++b)
        for (auto& row : frozen::band) compare (row, "b" + juce::String (b + 1) + "_", "Band " + juce::String (b + 1) + " ");
    hint = 2;
    for (int b = 0; b < kMaxBands; ++b)
        for (auto& row : frozen::later) compare (row, "b" + juce::String (b + 1) + "_", "Band " + juce::String (b + 1) + " ");
    for (auto& row : frozen::laterGlobal) compare (row, "", "");
    for (; index < all.size(); ++index)
        if (auto* prm = dynamic_cast<juce::RangedAudioParameter*> (all[index])) check (false, "new parameter " + prm->paramID + ", append it to the list:\n" + Seen (*prm).line());
    check ((int) (std::size (frozen::band) + std::size (frozen::later)) == ids::bandSuffixes.size(), "the list of band suffixes is complete");
});

static test::Suite identity ("processor: identity and layouts", []
{
    StMbProcessor p;
    check (p.getName() == "ST MB", "the name is ST MB");
    check (p.getBypassParameter() == &p.param (ids::bypass), "the host's bypass is our Bypass");
    bool empty = true;
    for (int b = 0; b < kMaxBands; ++b) empty = empty && ! p.isBandUsed (b);
    check (empty, "a fresh instance has no bands");

    using Set = juce::AudioChannelSet;
    auto accepts = [&p] (Set in, Set sc, Set out)
    {
        juce::AudioProcessor::BusesLayout l;
        l.inputBuses.add (in);  l.inputBuses.add (sc);  l.outputBuses.add (out);
        return p.checkBusesLayoutSupported (l);
    };
    const auto mono = Set::mono(), stereo = Set::stereo(), none = Set::disabled();
    for (auto sc : { none, mono, stereo })
    {
        check (accepts (stereo, sc, stereo), "stereo, side chain " + sc.getDescription());
        check (accepts (mono, sc, mono), "mono, side chain " + sc.getDescription());
    }
    check (! accepts (mono, none, stereo) && ! accepts (stereo, none, mono), "no mono to stereo and back");
    check (! accepts (Set::create5point1(), none, Set::create5point1()), "no surround");
    check (! accepts (stereo, Set::create5point1(), stereo), "no surround side chain");
    check (! accepts (none, none, none), "not without any channel");
});

static test::Suite blockSizes ("processor: block sizes", []
{
    // the engine works in chunks of at most 64 samples: the result must not depend on how the host cuts the sound
    Audio reference;
    for (int bs : { 64, 1, 7, 63, 65, 333, 2048 })
    {
        auto p = make (48000.0, bs);
        test::designState (*p);
        p->applyPendingChanges();
        const auto out = render (*p, 24000, bs);
        Result r;
        measure (r, out, 2);
        check (r.finite && r.peak < 4.0f, "block size " + juce::String (bs) + ": finite and bounded, peak " + num (r.peak));
        if (bs == 64) { reference = out; continue; }
        const float d = differenceDb (reference, out);
        check (d < -60.0f, "block size " + juce::String (bs) + " sounds like 64 (difference " + num (d, 1) + " dB)");
    }

    // sizes that change all the time, also larger than announced, and empty blocks
    auto p = make (48000.0, 256);
    test::designState (*p);
    Sound sound;
    juce::Random rng (3);
    bool ok = true;
    for (int i = 0; i < 150; ++i)
    {
        const auto r = play (*p, sound, 1, rng.nextInt (900));
        ok = ok && r.finite && r.peak < 4.0f;
    }
    check (ok, "changing, empty and too large blocks");
});

static test::Suite sampleRates ("processor: sample rates", []
{
    for (double fs : { 22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        for (int phase : { 0, 1 })
        {
            auto p = make (fs, 512);
            test::designState (*p);
            set (*p, ids::phase, (float) phase);
            p->applyPendingChanges();
            Sound sound;
            const auto r = play (*p, sound, (int) (0.3 * fs / 512.0), 512);
            const auto what = num (fs, 0) + " Hz, " + getPhaseNames()[phase];
            check (r.finite && r.peak < 4.0f, what + ": finite and bounded, peak " + num (r.peak));
            check (r.rmsDb() > -40.0f, what + ": there is sound (" + num (r.rmsDb(), 1) + " dB)");
            check (latencyIsRight (*p), what + ": latency");
        }
});

static test::Suite layouts ("processor: mono, stereo, side chain", []
{
    using Set = juce::AudioChannelSet;
    for (auto main : { Set::mono(), Set::stereo() })
        for (auto sc : { Set::disabled(), Set::mono(), Set::stereo() })
        {
            const auto what = main.getDescription() + ", side chain " + sc.getDescription();
            auto p = makeWithBuses (main, sc);
            check (p != nullptr, what + " is accepted");
            if (p == nullptr) continue;
            test::designState (*p);
            bool ok = true;
            Sound sound;
            for (int source = 0; source < 4; ++source)
                for (int channels = 0; channels < 5; ++channels)
                {
                    for (int b = 0; b < 4; ++b) { setBand (*p, b, "chan", (float) channels); setBand (*p, b, "sc_source", (float) source); }
                    const auto r = play (*p, sound, 6);
                    ok = ok && r.finite && r.peak < 4.0f && r.rmsDb() > -40.0f;
                }
            check (ok, what + ": every channel choice and every source");
        }

    // the side chain arrives, and only there
    auto p = makeWithBuses (Set::stereo(), Set::stereo());
    setBand (*p, 0, "used", 1);          setBand (*p, 0, "low", 20);      setBand (*p, 0, "high", 20000);
    setBand (*p, 0, "threshold", -30);   setBand (*p, 0, "range", 12);    setBand (*p, 0, "ratio", 100);
    auto deepest = [&p] (float mainLevel, float sideLevel)
    {
        Audio b (4, 512);
        float lowest = 0.0f;
        bool clean = true;
        for (int k = 0; k < 60; ++k)
        {
            for (int c = 0; c < 4; ++c)
                for (int i = 0; i < 512; ++i) b.setSample (c, i, (c < 2 ? mainLevel : sideLevel) * (float) std::sin (0.13 * (k * 512 + i)));
            hostBlock (*p, b);
            if (k > 40)
            {
                lowest = juce::jmin (lowest, p->getEngine().meters[0].gainChangeDb.load());
                clean = clean && b.getMagnitude (0, 0, 512) <= mainLevel * 1.5f;
            }
        }
        check (clean, "the side chain is never heard in the output");
        return lowest;
    };
    setBand (*p, 0, "sc_source", (float) (int) Source::sidechain);
    const float listening = deepest (0.01f, 0.7f);
    setBand (*p, 0, "sc_source", (float) (int) Source::band);
    const float deaf = deepest (0.01f, 0.7f);
    if (test::engineIsPlaceholder()) test::skipped ("a loud side chain turns a quiet band down");
    else
    {
        check (listening < -9.0f, "a loud side chain turns a quiet band down (" + num (listening, 1) + " dB)");
        check (deaf > -0.5f, "a band that listens to itself does not care about the side chain (" + num (deaf, 1) + " dB)");
    }
});

static test::Suite latency ("processor: latency", []
{
    auto p = make();
    test::designState (*p);
    Sound sound;
    juce::Random rng (11);

    auto changed = [&] (const juce::String& what)
    {
        p->applyPendingChanges();
        play (*p, sound, 2);
        check (latencyIsRight (*p), what + ": reported " + juce::String (p->getLatencySamples()) + ", the engine says "
               + juce::String (p->getEngine().latencyFor (p->getEngine().getPhase(), p->getEngine().getQuality(), p->getEngineSettings())));
        check (p->getEngine().getLatencySamples() == p->getLatencySamples(), what + ": the engine runs with " + juce::String (p->getEngine().getLatencySamples())
               + ", reported " + juce::String (p->getLatencySamples()));
    };
    for (int phase = 0; phase < 2; ++phase)
        for (int quality = 0; quality < 3; ++quality)
            for (int slope = 0; slope < 3; ++slope)
            {
                set (*p, ids::phase, (float) phase);  set (*p, ids::quality, (float) quality);  set (*p, ids::slope, (float) slope);
                const auto what = getPhaseNames()[phase] + ", oversampling " + getQualityNames()[quality] + ", " + getSlopeNames()[slope];
                changed (what);
                check (p->getEngine().getPhase() == (Phase) phase && p->getEngine().getQuality() == quality, what + ": the engine is set to it");
                setBand (*p, 2, "lookahead", 12.0f);   changed (what + ", lookahead 12 ms");
                setBand (*p, 2, "bypass", 1);          changed (what + ", that band bypassed");
                setBand (*p, 2, "bypass", 0);          changed (what + ", and on again");
                setBand (*p, 2, "used", 0);            changed (what + ", that band removed");
                setBand (*p, 2, "used", 1);            setBand (*p, 2, "lookahead", 0.0f);
                changed (what + ", lookahead 0 ms");
            }
    for (int i = 0; i < 40; ++i) { randomSetup (*p, rng); changed ("random setup " + juce::String (i)); }

    // a change reaches the host without help from the window, also when it comes from the audio thread
    {
        auto q = make();
        setBand (*q, 0, "used", 1);
        q->applyPendingChanges();
        std::thread audio ([&q] { set (*q, ids::phase, 1.0f); setBand (*q, 0, "lookahead", 7.0f); });
        audio.join();
        st::pumpMessages (0.25);
        check (q->getEngine().getPhase() == Phase::linear && latencyIsRight (*q), "automation on the audio thread is picked up");
    }

    // The sound really is as late as reported: without bands, with the bypass, and with the host's bypass, the output is the
    // delayed input.
    for (int phase = 0; phase < 2; ++phase)
        for (int quality = 0; quality < 3; ++quality)
            for (int kind = 0; kind < 3; ++kind)
            {
                auto q = make();
                set (*q, ids::phase, (float) phase);  set (*q, ids::quality, (float) quality);
                if (kind > 0) { test::designState (*q); setBand (*q, 3, "lookahead", 9.0f); }
                if (kind == 1) set (*q, ids::bypass, 1);
                q->applyPendingChanges();
                q->prepareToPlay (48000.0, 512);
                const int late = q->getLatencySamples(), blocks = 60;
                Sound s (5);
                Audio in (2, blocks * 512), out (2, blocks * 512);
                s.fill (in, 2, 48000.0);
                out.makeCopyOf (in);
                for (int k = 0; k < blocks; ++k)
                {
                    Audio part (out.getArrayOfWritePointers(), 2, k * 512, 512);
                    hostBlock (*q, part, kind == 2);
                }
                const int settle = 9600, n = blocks * 512 - settle;
                Audio expected (2, n), got (2, n);
                for (int c = 0; c < 2; ++c) { expected.copyFrom (c, 0, in, c, juce::jmax (0, settle - late), n); got.copyFrom (c, 0, out, c, settle, n); }
                const float d = differenceDb (expected, got);
                const char* kinds[] = { "no bands", "bypass", "the host's bypass" };
                check (d < -80.0f, getPhaseNames()[phase] + ", oversampling " + getQualityNames()[quality] + ", " + kinds[kind] + ": the input, "
                                   + juce::String (late) + " samples later (difference " + num (d, 1) + " dB)");
            }
});

static test::Suite states ("processor: state round trip", []
{
    juce::Random rng (21);
    for (int round = 0; round < 5; ++round)
    {
        StMbProcessor a;
        if (round > 0) randomise (a, rng);
        a.uiState.setProperty ("selectedBand", round, nullptr);
        juce::MemoryBlock saved;
        a.getStateInformation (saved);

        auto b = make();
        randomise (*b, rng);
        b->setStateInformation (saved.getData(), (int) saved.getSize());
        int wrong = 0;
        for (int i = 0; i < a.getParameters().size(); ++i)
        {
            const float x = position (a, i), y = position (*b, i);
            if (std::abs (x - y) > 2.0e-5f) { ++wrong; std::cout << "    " << a.getParameters()[i]->getName (60) << ": " << x << " became " << y << "\n"; }
        }
        check (wrong == 0, "every parameter comes back, round " + juce::String (round));
        check ((int) b->uiState.getProperty ("selectedBand") == round, "the window's state comes back");
        check (b->getEngine().getPhase() == (Phase) (int) raw (a, ids::phase) && latencyIsRight (*b), "the engine and the latency follow at once");

        juce::MemoryBlock again;
        b->getStateInformation (again);
        StMbProcessor c;
        c.setStateInformation (again.getData(), (int) again.getSize());
        float worst = 0.0f;
        for (int i = 0; i < a.getParameters().size(); ++i) worst = juce::jmax (worst, std::abs (position (a, i) - position (c, i)));
        check (worst < 2.0e-5f, "saving twice changes nothing more");
    }
});

static test::Suite brokenStates ("processor: broken and foreign sessions", []
{
    StMbProcessor donor;
    test::designState (donor);
    juce::MemoryBlock good;
    donor.getStateInformation (good);

    auto edited = [&good] (const std::function<void (juce::XmlElement& parameters, juce::XmlElement& root)>& edit)
    {
        auto xml = juce::AudioProcessor::getXmlFromBinary (good.getData(), (int) good.getSize());
        edit (*xml->getChildByName ("STATE"), *xml);
        juce::MemoryBlock m;
        juce::AudioProcessor::copyXmlToBinary (*xml, m);
        return m;
    };
    auto parameter = [] (juce::XmlElement& s, const juce::String& id) -> juce::XmlElement*
    {
        auto* e = s.getChildByAttribute ("id", id);
        check (e != nullptr, "the session holds " + id);
        return e;
    };
    auto load = [] (StMbProcessor& p, const juce::MemoryBlock& m, const juce::String& what)
    {
        p.setStateInformation (m.getData(), (int) m.getSize());
        st::pumpMessages (0.02);
        bool legal = true;
        for (auto* prm : p.getParameters()) legal = legal && prm->getValue() >= 0.0f && prm->getValue() <= 1.0f;   // false for NaN, too
        check (legal, what + ": every parameter is a legal value");
        for (int b = 0; b < kMaxBands; ++b)
        {
            const auto s = p.getBandSettings (b);
            legal = legal && s.lowHz >= limits::freqMin && s.highHz <= limits::freqMax && s.highHz >= s.lowHz * (limits::minWidth - 0.001f)
                    && s.scHighHz >= s.scLowHz * (limits::minWidth - 0.001f) && std::isfinite (s.thresholdDb) && std::isfinite (s.attackMs);
        }
        check (legal, what + ": the engine gets edges and numbers it can work with");
        Sound sound;
        const auto r = play (p, sound, 30);
        check (r.finite && r.peak < 100.0f, what + ": the sound stays finite, peak " + num (r.peak));
        check (latencyIsRight (p), what + ": latency");
    };

    {
        auto p = make();
        setBand (*p, 1, "ratio", 77.0f);
        set (*p, ids::mix, 12.0f);
        load (*p, edited ([&] (juce::XmlElement& s, juce::XmlElement&)
        {
            for (auto id : { juce::String ("b2_ratio"), ids::mix }) s.removeChildElement (parameter (s, id), true);
        }), "a session without some parameters");
        check (std::abs (raw (*p, "b2_ratio") - 4.0f) < 0.02f && std::abs (raw (*p, ids::mix) - 100.0f) < 0.01f, "missing parameters get their defaults, not what was there");
        check (std::abs (raw (*p, "b3_threshold") + 28.0f) < 0.02f, "the others are read");
    }
    {
        auto p = make();
        load (*p, edited ([&] (juce::XmlElement& s, juce::XmlElement&)
        {
            const std::pair<const char*, const char*> values[] = { { "b1_low", "-500" }, { "b1_high", "9e9" }, { "b2_threshold", "400" }, { "b2_range", "-3" },
                                                                   { "b2_attack", "0" }, { "b3_mode", "17" }, { "b3_chan", "-4" }, { "b4_sc_source", "99" },
                                                                   { "phase_mode", "5" }, { "oversampling", "12" }, { "slope", "7" }, { "b4_used", "3" } };
            for (auto& [id, v] : values)
                parameter (s, id)->setAttribute ("value", v);
        }), "values out of range");
        check (raw (*p, "b1_low") < 20.01f && raw (*p, "b2_threshold") < 0.01f, "they end at the nearest legal value");
    }
    {
        auto p = make();
        load (*p, edited ([&] (juce::XmlElement& s, juce::XmlElement&)
        {
            int i = 0;
            const char* junk[] = { "nan", "inf", "-inf", "abc", "" };
            for (auto* e : s.getChildWithTagNameIterator ("PARAM"))
                if (! e->getStringAttribute ("id").endsWith ("used")) e->setAttribute ("value", junk[i++ % 5]);
        }), "nan, inf and words for numbers");
        juce::MemoryBlock saved;
        p->getStateInformation (saved);
        const auto text = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize())->toString();
        check (! text.containsIgnoreCase ("nan") && ! text.contains ("inf\""), "and saving it again writes a healthy session");
    }
    {
        auto p = make();
        load (*p, edited ([&] (juce::XmlElement& s, juce::XmlElement&)
        {
            parameter (s, "b2_low")->setAttribute ("value", "5000");    // above its high edge
            parameter (s, "b3_low")->setAttribute ("value", "20000");
            parameter (s, "b3_high")->setAttribute ("value", "20");
            parameter (s, "b4_low")->setAttribute ("value", "30");      // on top of the others
        }), "crossed and overlapping edges");
    }
    {
        auto p = make();
        load (*p, edited ([&] (juce::XmlElement& s, juce::XmlElement& root)
        {
            root.setAttribute ("version", "99.0");
            for (auto id : { "b9_used", "b2_flavour", "tilt" })
            {
                auto* e = s.createNewChildElement ("PARAM");
                e->setAttribute ("id", id);
                e->setAttribute ("value", 0.5);
            }
            s.createNewChildElement ("MODULATION")->setAttribute ("depth", 3);
            root.createNewChildElement ("SOMETHING");
        }), "a session of a later version");
        check (std::abs (raw (*p, "b2_threshold") + 24.0f) < 0.02f, "what is known is read");
    }
    {
        auto p = make();
        test::designState (*p);
        const float before = raw (*p, "b2_threshold");
        juce::Random rng (5);
        juce::MemoryBlock noise ((size_t) 4000);
        for (size_t i = 0; i < noise.getSize(); ++i) noise[i] = (char) rng.nextInt (256);
        p->setStateInformation (noise.getData(), (int) noise.getSize());
        p->setStateInformation (good.getData(), (int) good.getSize() / 2);
        p->setStateInformation (nullptr, 0);
        check (std::abs (raw (*p, "b2_threshold") - before) < 1.0e-4f, "noise, half a session and nothing change nothing");
    }
});

static test::Suite presetSuite ("processor: presets", []
{
    auto p = make();
    const auto& list = p->presets.getPresets();
    const bool placeholder = test::engineIsPlaceholder();
    juce::StringArray names, categories;
    int factory = 0;
    for (int i = 0; i < (int) list.size(); ++i)
    {
        if (! list[(size_t) i].isFactory) continue;
        ++factory;
        const auto name = list[(size_t) i].name;
        check (! names.contains (name), "the name is there once: " + name);
        names.add (name);
        categories.addIfNotAlreadyThere (list[(size_t) i].category);

        check (p->presets.loadPreset (i), name + " loads");
        check (p->presets.getCurrentName() == name && ! p->presets.isModified(), name + ": shown as it is");
        int bands = 0;
        float reached = 0.0f;
        bool ordered = true, gap = false, gentle = true, legal = true;
        for (int b = 0; b < kMaxBands; ++b)
        {
            for (auto& suffix : ids::bandSuffixes)
            {
                // a value outside the range would be cut without a word
                // (Init begins as a new instance does: the channels linked by half)
                const float wanted = name == "Init" && suffix == "link" ? limits::newBandLink : (float) property (list[(size_t) i].state, ids::band (b, suffix));
                legal = legal && std::abs (wanted - raw (*p, ids::band (b, suffix))) <= 0.006f * juce::jmax (1.0f, std::abs (wanted));
            }
            if (! p->isBandUsed (b)) { gap = true; continue; }
            const auto s = p->getBandSettings (b);
            ordered = ordered && ! gap && s.lowHz >= reached - 0.01f && s.highHz >= s.lowHz * limits::minWidth;
            reached = s.highHz;
            gentle = gentle && s.rangeDb > 0.0f && s.rangeDb <= 12.0f && std::abs (s.gainDb) <= 3.0f && s.thresholdDb < -10.0f && s.ratio > 1.0f;
            legal = legal && ! s.solo && ! s.mute && ! s.bypass;
            ++bands;
        }
        check (ordered, name + ": bands in the first slots, from low to high, without overlap");
        check (gentle, name + ": moderate ranges and gains");
        check (legal, name + ": every value is in range, nothing soloed, muted or bypassed");
        check (bands > 0 || name == "Init", name + ": has bands");
        check (latencyIsRight (*p), name + ": latency");

        // at a normal level it changes the sound, but not the balance of a mix
        Sound sound;
        play (*p, sound, 60);
        Result r;
        Audio b (2, 512);
        Result in;
        std::array<float, kMaxBands> strongest {};
        for (int k = 0; k < 120; ++k)
        {
            sound.fill (b, 2, 48000.0);
            measure (in, b, 2);
            hostBlock (*p, b);
            measure (r, b, 2);
            for (int n = 0; n < kMaxBands; ++n)
                if (const float c = p->getEngine().meters[(size_t) n].gainChangeDb.load(); std::abs (c) > std::abs (strongest[(size_t) n])) strongest[(size_t) n] = c;
        }
        check (r.finite && r.peak < 2.0f, name + ": finite and bounded, peak " + num (r.peak));
        check (std::abs (r.rmsDb() - in.rmsDb()) < 6.0f, name + ": stays near the level of the input (" + num (r.rmsDb() - in.rmsDb(), 1) + " dB)");
        juce::String shown;
        for (int n = 0; n < bands; ++n) shown << " " << num (strongest[(size_t) n], 1);
        std::cout << "    " << name.paddedRight (' ', 26) << " level " << num (r.rmsDb() - in.rmsDb(), 1).paddedLeft (' ', 5) << " dB, most change per band:" << shown << "\n";
        float most = 0.0f;
        bool hearsItself = bands > 0;   // turns down what is too loud in the sound it gets
        for (int n = 0; n < bands; ++n)
        {
            const auto s = p->getBandSettings (n);
            most = juce::jmin (most, strongest[(size_t) n]);
            hearsItself = hearsItself && s.mode == (int) Mode::compress && s.source == (int) Source::band;
        }
        if (! placeholder && hearsItself) check (most < -0.5f, name + ": does something at a normal level (" + num (most, 1) + " dB)");
        if (! placeholder)
            for (int n = 0; n < bands; ++n)
                check (std::abs (strongest[(size_t) n]) <= p->getBandSettings (n).rangeDb + 0.1f, name + ": band " + juce::String (n + 1) + " stays within its range");
    }
    check (factory >= 20, juce::String (factory) + " factory presets");
    check (list.front().name == "Init" && categories.size() >= 8, "Init first, then the categories: " + categories.joinIntoString (", "));
    if (placeholder) test::skipped ("the presets work at a normal level and stay within their ranges");
});

static test::Suite presetFiles ("processor: user presets", []
{
    auto p = make();
    const auto dir = p->presets.getUserDirectory();
    if (! test::homeIsScratch())
    {
        std::cout << "  left out: it would write into " << dir.getFullPathName() << "\n";
        return;
    }
    test::designState (*p);
    const juce::String name ("Saved by the tests");
    check (p->presets.saveUserPreset (name), "a user preset is saved");
    setBand (*p, 1, "threshold", -50.0f);
    check (p->presets.isModified(), "a change is noticed");
    const int index = p->presets.getCurrentIndex();
    check (p->presets.loadPreset (index) && std::abs (raw (*p, "b2_threshold") + 24.0f) < 0.02f, "and loads as it was");

    // a damaged file
    const auto file = p->presets.getPresets()[(size_t) index].file;
    file.replaceWithText (file.loadFileAsString().replace ("value=\"-24", "value=\"nan\" was=\"-24"));
    p->presets.loadPreset (index);
    Sound sound;
    check (std::isfinite (raw (*p, "b2_threshold")) && play (*p, sound, 20).finite, "a preset file with nan in it is repaired");
    file.deleteFile();
    p->presets.rescanUserPresets();
});

static test::Suite newInstance ("processor: new instance and old sessions", []
{
    auto p = make();
    auto linksAre = [&p] (float percent)
    {
        bool all = true;
        for (int b = 0; b < kMaxBands; ++b) all = all && std::abs (raw (*p, ids::band (b, "link")) - percent) < 0.001f;
        return all;
    };
    check (linksAre (50.0f) && ! p->presets.isModified() && ! p->undoManager.canUndo(), "a new instance links by half, unmodified, with nothing to undo");
    check (std::abs (p->param ("b1_link").getDefaultValue() - 1.0f) < 1.0e-6f, "the default is the released one");
    for (int i : { 1, 0 }) p->presets.loadPreset (i);
    check (p->presets.getCurrentName() == "Init" && linksAre (50.0f) && ! p->presets.isModified(), "so does Init");
    p->presets.loadPreset (4);
    check (linksAre (100.0f), "other factory presets link as they did");

    // a session of 0.1.8 has no word for what came later
    test::designState (*p);
    setBand (*p, 1, "release", 5.0f);
    setBand (*p, 1, "release_fast", 0.4f);
    set (*p, ids::delta, 1.0f);
    juce::MemoryBlock now;
    p->getStateInformation (now);
    auto xml = juce::AudioProcessor::getXmlFromBinary (now.getData(), (int) now.getSize());
    auto* state = xml->getChildByName ("STATE");
    for (int i = state->getNumChildElements(); --i >= 0;)
        if (const auto id = state->getChildElement (i)->getStringAttribute ("id"); id == ids::delta || id.endsWith ("release_fast")) state->removeChildElement (state->getChildElement (i), true);
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary (*xml, old);
    auto q = make();
    q->setStateInformation (old.getData(), (int) old.getSize());
    check (std::abs (q->getBandSettings (1).releaseMs - 5.0f) < 0.001f && ! q->getEngineSettings().delta && std::abs (raw (*q, "b2_link") - 100.0f) < 0.001f, "it gets what it had: 5 ms, the link it says, no Delta");
    q->setStateInformation (now.getData(), (int) now.getSize());
    check (std::abs (q->getBandSettings (1).releaseMs - 0.4f) < 0.001f, "a new one comes back with its release");
    setBand (*q, 1, "release", 60.0f);
    check (std::abs (q->getBandSettings (1).releaseMs - 60.0f) < 0.01f, "above 5 ms the released parameter is the release");

    // Delta and Bypass are no part of the sound
    for (auto& id : { ids::delta, ids::bypass })
    {
        const auto name = p->param (id).getName (32);
        set (*p, id, 1.0f);
        p->presets.loadPreset (3);
        check (raw (*p, id) > 0.5f, "a preset leaves " + name + " on");
        p->ab.toggle();
        st::pumpMessages (0.01);
        set (*p, id, 0.0f);
        p->ab.toggle();
        st::pumpMessages (0.01);
        check (raw (*p, id) < 0.5f, "A / B leave it as it is");
        p->presets.loadPreset (2);
        check (raw (*p, id) < 0.5f, "and a preset leaves it off");
        p->ab.toggle();
        st::pumpMessages (0.01);
        check (raw (*p, id) < 0.5f, "also on the other side");
    }
});

static test::Suite abSuite ("processor: A / B and undo", []
{
    auto p = make();
    test::designState (*p);
    p->ab.toggle();
    check (p->ab.getActive() == 1 && std::abs (raw (*p, "b2_threshold") + 24.0f) < 0.02f, "B starts as a copy of A");
    setBand (*p, 1, "threshold", -40.0f);
    setBand (*p, 1, "lookahead", 15.0f);
    set (*p, ids::phase, 1.0f);
    p->applyPendingChanges();
    const int lateB = p->getLatencySamples();
    p->ab.toggle();
    p->applyPendingChanges();
    check (std::abs (raw (*p, "b2_threshold") + 24.0f) < 0.02f && raw (*p, ids::phase) < 0.5f && latencyIsRight (*p), "A is as it was, with its latency");
    p->ab.toggle();
    st::pumpMessages (0.12);   // without help: the timer
    check (std::abs (raw (*p, "b2_threshold") + 40.0f) < 0.02f && p->getLatencySamples() == lateB, "B is as it was, with its latency");
    p->ab.copyActiveToOther();
    p->ab.toggle();
    check (std::abs (raw (*p, "b2_threshold") + 40.0f) < 0.02f, "copied to A");

    auto q = make();
    test::designState (*q);
    q->apvts.copyState();                   // (writes the values into the tree, as the state's own timer does)
    q->undoManager.clearUndoHistory();
    auto edit = [&q] (const juce::String& id, float v)
    {
        q->undoManager.beginNewTransaction (id);
        auto& prm = q->param (id);
        prm.beginChangeGesture();
        set (*q, id, v);
        prm.endChangeGesture();
        q->apvts.copyState();
    };
    edit ("b2_threshold", -33.0f);
    edit ("b2_lookahead", 18.0f);
    q->applyPendingChanges();
    const int late = q->getLatencySamples();
    check (q->undoManager.undo(), "undo");
    q->applyPendingChanges();
    check (std::abs (raw (*q, "b2_lookahead") - 1.0f) < 0.02f && std::abs (raw (*q, "b2_threshold") + 33.0f) < 0.02f && latencyIsRight (*q), "undo takes back one step, with its latency");
    check (q->undoManager.undo() && std::abs (raw (*q, "b2_threshold") + 24.0f) < 0.02f, "and the one before");
    check (q->undoManager.redo() && q->undoManager.redo() && std::abs (raw (*q, "b2_lookahead") - 18.0f) < 0.02f, "redo brings both back");
    q->applyPendingChanges();
    check (q->getLatencySamples() == late, "and the latency");
});

static test::Suite randomSuite ("processor: random setups", []
{
    auto p = make();
    juce::Random rng (77);
    Sound sound;
    float loudest = 0.0f;
    bool finite = true;
    // setups a person could make: the level may rise by the gains that were set, not by more
    for (int i = 0; i < 120; ++i)
    {
        randomSetup (*p, rng);
        p->applyPendingChanges();
        float limitDb = raw (*p, ids::inputGain) + raw (*p, ids::outputGain), most = 0.0f;
        for (int b = 0; b < kMaxBands; ++b)
            if (p->isBandUsed (b)) most = juce::jmax (most, juce::jmax (0.0f, raw (*p, ids::band (b, "gain"))) + (raw (*p, ids::band (b, "mode")) > 1.5f ? raw (*p, ids::band (b, "range")) : 0.0f));
        play (*p, sound, 4);
        const auto r = play (*p, sound, 8);
        finite = finite && r.finite;
        loudest = juce::jmax (loudest, r.peak);
        const float peakDb = juce::Decibels::gainToDecibels (r.peak);
        check (r.finite && peakDb < juce::jmax (0.0f, limitDb + most) + 12.0f, "setup " + juce::String (i) + ": peak " + num (peakDb, 1) + " dB with gains of "
               + num (limitDb, 1) + " and up to " + num (most, 1) + " dB");
    }
    // anything at all, also bands on top of each other, changing with every block
    for (int i = 0; i < 400; ++i)
    {
        for (int k = 0; k < 12; ++k) p->getParameters()[rng.nextInt (p->getParameters().size())]->setValueNotifyingHost (rng.nextFloat());
        if (i % 9 == 0) p->applyPendingChanges();
        finite = finite && play (*p, sound, 1, 1 + rng.nextInt (700)).finite;
    }
    check (finite, "always finite");
    // and it recovers: back to nothing, the sound is the input again
    p->presets.loadPreset (0);
    p->applyPendingChanges();
    play (*p, sound, 60);
    Audio in (2, 20480), out;
    Sound s (9);
    s.fill (in, 2, 48000.0);
    out.makeCopyOf (in);
    for (int k = 0; k < 40; ++k) { Audio part (out.getArrayOfWritePointers(), 2, k * 512, 512); hostBlock (*p, part); }
    const int late = p->getLatencySamples(), n = 20480 - 4096 - late;
    Audio a (2, n), b (2, n);
    for (int c = 0; c < 2; ++c) { a.copyFrom (c, 0, in, c, 4096, n); b.copyFrom (c, 0, out, c, 4096 + late, n); }
    check (differenceDb (a, b) < -80.0f, "Init after all that: the input again (" + num (differenceDb (a, b), 1) + " dB)");
    std::cout << "    loudest peak " << num (loudest) << "\n";
});

static test::Suite threads ("processor: changes while it plays", []
{
    // a real audio thread, and everything else that happens on the message thread meanwhile
    auto p = make (48000.0, 128);
    test::designState (*p);
    std::atomic<bool> stop { false }, finite { true };
    std::atomic<int> blocks { 0 };
    std::thread audio ([&]
    {
        Sound sound;
        juce::Random rng (1);
        while (! stop.load())
        {
            if (! play (*p, sound, 1, 1 + rng.nextInt (256)).finite) finite = false;
            if (rng.nextInt (20) == 0) setBand (*p, rng.nextInt (kMaxBands), "lookahead", 20.0f * rng.nextFloat());   // automation
            if (rng.nextInt (50) == 0) p->reset();
            ++blocks;
        }
    });
    juce::Random rng (2);
    std::vector<juce::MemoryBlock> sessions (4);
    for (auto& s : sessions) { StMbProcessor d; randomSetup (d, rng); d.getStateInformation (s); }
    const auto end = juce::Time::getMillisecondCounterHiRes() + 4000.0;
    int rounds = 0;
    while (juce::Time::getMillisecondCounterHiRes() < end)
    {
        switch (rng.nextInt (8))
        {
            case 0: { auto& s = sessions[(size_t) rng.nextInt (4)]; p->setStateInformation (s.getData(), (int) s.getSize()); break; }
            case 1: p->presets.loadPreset (rng.nextInt ((int) p->presets.getPresets().size())); break;
            case 2: p->ab.toggle(); break;
            case 3: set (*p, ids::phase, (float) rng.nextInt (2)); break;
            case 4: set (*p, ids::quality, (float) rng.nextInt (3)); break;
            case 5: setBand (*p, rng.nextInt (kMaxBands), "used", (float) rng.nextInt (2)); break;
            case 6: { juce::MemoryBlock m; p->getStateInformation (m); break; }
            default: p->undoManager.undo(); break;
        }
        st::pumpMessages (0.004);
        ++rounds;
    }
    stop = true;
    audio.join();
    st::pumpMessages (0.15);
    check (finite.load() && blocks > 100 && rounds > 50, juce::String (rounds) + " changes over " + juce::String (blocks.load()) + " blocks, always finite");
    check (latencyIsRight (*p), "the latency is right at the end");
    check (p->getEngine().getPhase() == (Phase) (int) raw (*p, ids::phase) && p->getEngine().getQuality() == (int) raw (*p, ids::quality), "so are phase and oversampling");
});

static test::Suite brokenInput ("processor: broken input", []
{
    auto p = make();
    test::designState (*p);
    Sound sound;
    play (*p, sound, 20);
    for (float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1.0e30f })
    {
        Audio b (2, 512);
        sound.fill (b, 2, 48000.0);
        b.setSample (0, 100, bad);
        b.setSample (1, 300, -bad);
        hostBlock (*p, b);
        Result r;
        measure (r, b, 2);
        check (r.finite && r.peak < 4.0f, "one bad sample goes in, none comes out");
        check (play (*p, sound, 40).rmsDb() > -40.0f, "and the sound goes on");
        const auto m = p->inputMeter.read();
        check (std::isfinite (m.rms[0]) && m.peak[0] < 4.0f, "the meters survive it, too");
    }
    // silence in, silence out (no noise, no slow numbers)
    Audio b (2, 512);
    for (int k = 0; k < 200; ++k) { b.clear(); hostBlock (*p, b); }
    check (b.getMagnitude (0, 512) < 1.0e-6f, "silence stays silent");
});

static test::Suite instances ("processor: two instances", []
{
    auto alone = make();
    test::designState (*alone);
    alone->applyPendingChanges();
    const auto expected = render (*alone, 24576, 512);

    auto a = make();
    auto b = make (96000.0, 333);
    test::designState (*a);
    a->applyPendingChanges();
    juce::Random rng (4);
    Sound ours, theirs;
    Audio got (2, 24576);
    ours.fill (got, 2, 48000.0);
    for (int k = 0; k < 48; ++k)
    {
        randomSetup (*b, rng);
        b->applyPendingChanges();
        play (*b, theirs, 1, 333);
        Audio part (got.getArrayOfWritePointers(), 2, k * 512, 512);
        hostBlock (*a, part);
    }
    check (differenceDb (expected, got) < -120.0f, "what another instance does changes nothing here");
    check (a->getInstanceUid() != b->getInstanceUid() && a->getInstanceUid() != 0, "each has its own identity");
});

static test::Suite prepares ("processor: prepared again and again", []
{
    auto fresh = make();
    test::designState (*fresh);
    set (*fresh, ids::quality, 1.0f);
    fresh->prepareToPlay (48000.0, 512);
    const auto expected = render (*fresh, 24000, 512);

    auto p = make();
    test::designState (*p);
    set (*p, ids::quality, 1.0f);
    Sound sound (8);
    bool ok = true;
    for (int round = 0; round < 3; ++round)
        for (double fs : { 44100.0, 192000.0, 48000.0, 96000.0 })
        {
            p->releaseResources();
            p->setRateAndBufferSizeDetails (fs, 64 << round);
            p->prepareToPlay (fs, 64 << round);
            p->prepareToPlay (fs, 64 << round);
            const auto r = play (*p, sound, 20, 64 << round, 2.0f);
            ok = ok && r.finite && latencyIsRight (*p);
        }
    check (ok, "finite, and the latency is right every time");
    p->setRateAndBufferSizeDetails (48000.0, 512);
    p->prepareToPlay (48000.0, 512);
    const auto again = render (*p, 24000, 512);
    check (differenceDb (expected, again) < -100.0f, "prepared again it sounds like a fresh one (" + num (differenceDb (expected, again), 1) + " dB)");
    play (*p, sound, 20);
    p->reset();
    const auto afterReset = render (*p, 24000, 512);
    check (differenceDb (expected, afterReset) < -60.0f, "and after a reset, too (" + num (differenceDb (expected, afterReset), 1) + " dB)");

    // a host may ask for sound before anything else, or close right away
    StMbProcessor early;
    Audio b (2, 64);
    b.clear();
    juce::MidiBuffer midi;
    early.processBlock (b, midi);
    early.applyPendingChanges();
    early.reset();
    check (b.getMagnitude (0, 64) < 1.0e-6f, "a block before prepareToPlay does no harm");
});

#if JUCE_MAC
namespace
{
    // (no thread_local here: its first use on a thread allocates, which would call this again and again)
    std::atomic<bool> watched { false };
    std::atomic<int> allocations { 0 };
    pthread_t watchedThread {};
    void countAllocation (uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t)
    {
        if (watched.load() && pthread_equal (pthread_self(), watchedThread) != 0) ++allocations;
    }
}
#endif

static test::Suite realTime ("processor: no memory on the audio thread", []
{
   #if JUCE_MAC
    auto p = make();
    test::designState (*p);
    set (*p, ids::quality, 1.0f);
    p->applyPendingChanges();
    Sound sound;
    play (*p, sound, 10);
    Audio b (2, 512);
    juce::Random rng (6);
    juce::MidiBuffer midi;
    watchedThread = pthread_self();
    malloc_logger = countAllocation;
    watched = true;
    { juce::HeapBlock<char> probe ((size_t) rng.nextInt ({ 100, 200 })); asm volatile ("" : : "r" (probe.get()) : "memory"); }
    const int seen = allocations.exchange (0);
    for (int k = 0; k < 200; ++k)
    {
        watched = false;
        sound.fill (b, 2, 48000.0);
        // automation between the blocks, everything that does not need a new configuration
        const int band = rng.nextInt (kMaxBands);
        setBand (*p, band, ids::bandSuffixes[rng.nextInt (ids::bandSuffixes.size())], 0.0f);
        setBand (*p, band, "low", 50.0f + 8000.0f * rng.nextFloat());
        setBand (*p, band, "used", 1.0f);
        setBand (*p, band, "lookahead", 20.0f * rng.nextFloat());
        set (*p, ids::slope, (float) rng.nextInt (3));
        set (*p, ids::delta, (float) ((k / 10) % 2));
        watched = true;
        p->processBlock (b, midi);
        if (k % 40 == 0) p->reset();
    }
    watched = false;
    malloc_logger = nullptr;
    check (seen > 0, "(the counter works)");
    check (allocations.load() == 0, "processBlock asked for or released memory " + juce::String (allocations.load()) + " times in 200 blocks");
   #else
    std::cout << "  (checked on macOS)\n";
   #endif
});

static test::Suite cpu ("processor: CPU", []
{
    auto print = [] (const juce::String& what, const std::function<void (StMbProcessor&)>& setup)
    {
        auto p = make();
        setup (*p);
        p->applyPendingChanges();
        Sound sound;
        Audio source (2, 512 * 64), b (2, 512);
        sound.fill (source, 2, 48000.0);
        double ms = 0.0;
        const int blocks = 500;
        juce::MidiBuffer midi;
        for (int k = 0; k < blocks; ++k)
        {
            for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, source, c, 512 * (k % 64), 512);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            p->processBlock (b, midi);
            ms += juce::Time::getMillisecondCounterHiRes() - t0;
        }
        const double percent = 100.0 * ms / (blocks * 512 / 48.0);
        std::cout << "    " << what.paddedRight (' ', 46) << num (percent) << " % of one core\n";
        check (percent < 60.0, what + " runs in real time with room");
    };
    auto eight = [] (StMbProcessor& p)
    {
        for (int b = 0; b < kMaxBands; ++b)
        {
            setBand (p, b, "used", 1);
            setBand (p, b, "low", 20.0f * std::pow (1000.0f, (float) b / 8.0f));
            setBand (p, b, "high", 20.0f * std::pow (1000.0f, (float) (b + 1) / 8.0f));
        }
    };
    print ("no bands", [] (StMbProcessor&) {});
    print ("four bands", [] (StMbProcessor& p) { test::designState (p); });
    print ("eight bands", eight);
    print ("eight bands, 48 dB/oct, 4x, lookahead", [&] (StMbProcessor& p)
        { eight (p); set (p, ids::quality, 2); set (p, ids::slope, 2); for (int b = 0; b < kMaxBands; ++b) setBand (p, b, "lookahead", 5); });
    print ("eight bands, linear phase, 48 dB/oct", [&] (StMbProcessor& p) { eight (p); set (p, ids::phase, 1); set (p, ids::slope, 2); });
    if (test::engineIsPlaceholder()) test::skipped ("these numbers say nothing yet");
});

//==============================================================================
static test::Suite windowSuite ("processor: window opens and closes", []
{
    auto p = make();
    test::designState (*p);
    for (int i = 0; i < 3; ++i)
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
        check (dynamic_cast<StMbEditor*> (ed.get()) != nullptr && ed->getWidth() > 0, "the window opens");
        juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true);
        juce::Graphics g (img);
        ed->paintEntireComponent (g, true);
        if (i == 1) { p->presets.loadPreset (1); st::pumpMessages (0.05); }
        if (i == 2) { p->presets.loadPreset (0); st::pumpMessages (0.05); }
    }
    p.reset();
    st::pumpMessages (0.05);
});

static test::Suite stripSuite ("processor: multiview module", []
{
    auto p = make();
    auto other = make();
    juce::AudioProcessor::TrackProperties one, two;
    one.name = juce::String ("Lead Vocal");
    two.name = juce::String ("Mix Bus");
    p->updateTrackProperties (one);
    other->updateTrackProperties (two);
    test::designState (*other);
    st::InstanceRegistry::get().flush();
    {
        st::MultiView::Options o;
        o.leftmostKind = "ST MB";
        st::MultiView mv (*p, o);
        mv.setSize (1040, 690);
        mv.refresh();
        check (mv.getNumRows() == 2, "one row per track");
        auto* empty = dynamic_cast<BandStrip*> (mv.getModuleComponent (p->getInstanceUid()));
        auto* s = dynamic_cast<BandStrip*> (mv.getModuleComponent (other->getInstanceUid()));
        if (s == nullptr || empty == nullptr) { check (false, "both have a card"); return; }
        check (empty->getSelectedBand() == -1, "an empty instance has no band to show");
        mv.openCard (other->getInstanceUid(), false);
        check (s->getSelectedBand() == 1 && s->getNumKnobs() == 6, "opened: six knobs of the band selected in the window");
        auto pillOf = [s] (int band)
        {
            for (auto& h : s->getHandlesNow()) if (h.name.startsWith ("Band " + juce::String (band + 1) + " ")) return h.area.getCentre();
            return juce::Point<float>();
        };
        st::testing::click (*s, pillOf (3));
        check (s->getSelectedBand() == 3 && &s->getKnob (0)->getParameter() == &other->param ("b4_threshold"), "a click on a band's pill brings its knobs");
        st::testing::checkCard (*other, [] (bool ok, const juce::String& what) { check (ok, what); });
        for (int i = 0; i < 6; ++i)
            st::testing::checkGesturesAt (*s->getKnob (i), s->getKnob (i)->getLocalBounds().getCentre().toFloat(), s->getKnob (i)->getParameter(), [] (bool ok, const juce::String& what) { check (ok, "module: " + what); });
        st::testing::click (*s, pillOf (3));
        // bands that come and go elsewhere
        setBand (*other, 3, "used", 0.0f);
        s->tick (0.03);
        check (s->getSelectedBand() == 0 && s->getNumKnobs() == 6, "the band is removed: the first one is shown");
        setBand (*p, 2, "used", 1.0f);
        empty->tick (0.03);
        check (empty->getSelectedBand() == 2, "the first band of an empty instance is shown at once");

        juce::Image img (juce::Image::ARGB, 1040, 690, true);
        juce::Graphics g (img);
        mv.paintEntireComponent (g, true);

        other.reset();
        st::InstanceRegistry::get().flush();
        check (mv.getNumRows() == 1, "an instance that is closed leaves the multiview");
    }

    // what it costs: a frame of one module at 2x
    test::designState (*p);
    auto view = p->createStripView();
    view->setSize (p->getStripWidth (148), 148);
    auto* s = dynamic_cast<BandStrip*> (view.get());
    juce::Image img (juce::Image::ARGB, view->getWidth() * 2, 296, true);
    Sound sound;
    double ms = 0.0;
    for (int i = 0; i < 60; ++i)
    {
        play (*p, sound, 3);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        s->tick (1.0 / 30.0);
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (2.0f));
        view->paintEntireComponent (g, true);
        ms += juce::Time::getMillisecondCounterHiRes() - t0;
    }
    std::cout << "    one frame of the module at 2x: " << num (ms / 60.0) << " ms\n";
    check (ms / 60.0 < 8.0, "a frame of the module is cheap");
});

//==============================================================================
namespace
{
/** The module alone, at the heights the multiview uses. */
struct StripSheet : juce::Component
{
    std::vector<std::unique_ptr<juce::Component>> strips;
    explicit StripSheet (StMbProcessor& p)
    {
        int y = 10, w = 0;
        for (int h : { 56, 116, 148 })
        {
            auto s = p.createStripView();
            const int sw = p.getStripWidth (h);
            addAndMakeVisible (*s);
            s->setBounds (10, y, sw, h);
            y += h + 10;
            w = juce::jmax (w, sw);
            strips.push_back (std::move (s));
        }
        setSize (w + 20, y);
    }
    void paint (juce::Graphics& g) override { g.fillAll (st::Theme::get().bg0); }
};

/** The multiview with a few tracks, each with its own music. */
struct Tracks : juce::Component, juce::Timer
{
    std::vector<std::unique_ptr<StMbProcessor>> others;
    std::unique_ptr<st::MultiView> view;
    st::LookAndFeel look;   // the window brings it otherwise
    explicit Tracks (StMbProcessor& own)
    {
        setLookAndFeel (&look);
        auto name = [] (StMbProcessor& p, const char* track) { juce::AudioProcessor::TrackProperties t; t.name = juce::String (track); p.updateTrackProperties (t); };
        name (own, "Mix Bus");
        const std::pair<const char*, const char*> tracks[] = { { "Lead Vocal", "Vocal Balance" }, { "Drums", "Drum Bus Punch" }, { "Room", "Bring Up the Room" }, { "Keys", "Init" } };
        for (auto& [track, preset] : tracks)
        {
            auto p = make();
            for (int i = 0; i < (int) p->presets.getPresets().size(); ++i) if (p->presets.getPresets()[(size_t) i].name == preset) p->presets.loadPreset (i);
            name (*p, track);
            others.push_back (std::move (p));
        }
        st::InstanceRegistry::get().flush();
        st::MultiView::Options o;
        o.leftmostKind = "ST MB";
        view = std::make_unique<st::MultiView> (own, o);
        addAndMakeVisible (*view);
        setSize (1040, 690);
        view->setBounds (getLocalBounds());
        view->refresh();
        startTimerHz (60);
    }
    ~Tracks() override { stopTimer(); view.reset(); setLookAndFeel (nullptr); }
    void timerCallback() override { for (auto& p : others) test::runMusic (*p, 2); }
};

test::ViewShot strips ("10_strip", test::designState, [] (StMbProcessor& p) -> std::unique_ptr<juce::Component> { return std::make_unique<StripSheet> (p); });
test::ViewShot stripsEmpty ("11_strip_empty", {}, [] (StMbProcessor& p) -> std::unique_ptr<juce::Component> { return std::make_unique<StripSheet> (p); });
test::ViewShot stripsBypassed ("12_strip_bypassed", [] (StMbProcessor& p) { test::designState (p); set (p, ids::bypass, 1); setBand (p, 2, "bypass", 1); },
                               [] (StMbProcessor& p) -> std::unique_ptr<juce::Component> { return std::make_unique<StripSheet> (p); });
test::ViewShot stripsUp ("13_strip_upward", [] (StMbProcessor& p) { test::designState (p); for (int b = 0; b < 4; ++b) setBand (p, b, "mode", 2); },
                         [] (StMbProcessor& p) -> std::unique_ptr<juce::Component> { return std::make_unique<StripSheet> (p); });
test::ViewShot multiview ("14_multiview", test::designState, [] (StMbProcessor& p) -> std::unique_ptr<juce::Component> { return std::make_unique<Tracks> (p); }, 90);
}
