#include "FactoryPresets.h"
#include "Params.h"

namespace stmb
{

namespace
{
    using Values = std::vector<std::pair<juce::String, float>>;

    constexpr float open = 0.0f;   // an edge without a filter: the band reaches to the end of the spectrum

    /** One band: edges, then threshold / range / ratio, then attack / release. Everything else starts at its default and
        is set by the chained calls. */
    struct Band
    {
        float low, high, threshold, range, ratio, attack, release;
        std::vector<std::pair<const char*, float>> more {};

        Band with (const char* suffix, float v) const { auto b = *this; b.more.push_back ({ suffix, v }); return b; }
        Band gain (float db) const       { return with ("gain", db); }
        Band knee (float db) const       { return with ("knee", db); }
        Band look (float ms) const       { return with ("lookahead", ms); }
        Band autoRelease() const         { return with ("auto_release", 1.0f); }
        Band mode (Mode m) const         { return with ("mode", (float) (int) m); }
        Band on (Channels c) const       { return with ("chan", (float) (int) c); }
        Band hears (Source s) const      { return with ("sc_source", (float) (int) s); }
    };

    /** Bands go into the slots in the order given: write them from low to high, so the colours run as in ST EQ. */
    Values bands (std::initializer_list<Band> list, Values global = {})
    {
        auto v = std::move (global);
        int slot = 0;
        for (const auto& b : list)
        {
            auto set = [&v, slot] (const char* suffix, float x) { v.push_back ({ ids::band (slot, suffix), x }); };
            set ("used", 1.0f);
            set ("low", juce::exactlyEqual (b.low, open) ? limits::freqMin : b.low);
            set ("high", juce::exactlyEqual (b.high, open) ? limits::freqMax : b.high);
            set ("threshold", b.threshold);  set ("range", b.range);      set ("ratio", b.ratio);
            set ("attack", b.attack);        set ("release", b.release);
            for (auto& [suffix, x] : b.more) set (suffix, x);
            ++slot;
        }
        return v;
    }
}

/*  Levels: written for tracks and mixes around -18 dBFS RMS. A band hears the peaks of its own part of the sound: at that
    level about -22 dB in the lows, -16 in the low mids, -21 in the presence and -30 in the air, 5 to 8 dB more on the hits.
    The thresholds sit there, so in the middle of the music about half the range is used (checked with synthetic mixes,
    drums, vocals, bass and guitars). Ranges are small on purpose: a hot recording can not push a band too far. */
void registerFactoryPresets (st::PresetManager& pm)
{
    auto add = [&pm] (const char* name, const char* category, const Values& v) { pm.addFactoryPreset (name, category, v); };
    const std::pair<juce::String, float> linearPhase { ids::phase, (float) (int) Phase::linear };

    // "Init" (no bands) comes from the shell, first in the menu

    add ("Three Band Start", "Basics", bands ({
        Band { open, 160, -20, 6, 2, 30, 200 }.knee (10),
        Band { 160, 3000, -17, 6, 2, 15, 150 }.knee (10),
        Band { 3000, open, -26, 6, 2, 5, 90 }.knee (10) }));
    add ("Four Band Start", "Basics", bands ({
        Band { open, 120, -20, 6, 2, 30, 200 }.knee (10),
        Band { 120, 800, -18, 6, 2, 20, 160 }.knee (10),
        Band { 800, 5000, -23, 6, 2, 10, 120 }.knee (10),
        Band { 5000, open, -30, 6, 2, 4, 80 }.knee (10) }));
    add ("Full Range Glue", "Basics", bands ({
        Band { open, open, -13, 4, 2, 30, 200 }.knee (12).autoRelease().gain (1.5f) }));

    // mix bus: wide knees, low ratios, slow in the lows
    add ("Mix Bus Glue", "Mix Bus", bands ({
        Band { open, 110, -19, 4, 1.8f, 40, 220 }.knee (12).autoRelease(),
        Band { 110, 1200, -17, 3, 1.6f, 30, 180 }.knee (12).autoRelease(),
        Band { 1200, 6000, -22, 3, 1.6f, 20, 140 }.knee (12).autoRelease(),
        Band { 6000, open, -31, 3, 1.6f, 10, 100 }.knee (12).autoRelease() }, { { ids::outputGain, 1.0f } }));
    add ("Mastering Touch", "Mix Bus", bands ({
        Band { open, 140, -18, 2.5f, 1.5f, 50, 250 }.knee (14).autoRelease().look (5),
        Band { 140, 4000, -15, 2, 1.4f, 30, 200 }.knee (14).autoRelease().look (5),
        Band { 4000, open, -27, 2.5f, 1.5f, 15, 120 }.knee (14).autoRelease().look (5) }, { linearPhase, { ids::outputGain, 0.8f } }));
    add ("Steady Low End", "Mix Bus", bands ({
        Band { 30, 130, -21, 5, 3, 25, 160 }.knee (8).gain (1) }));
    add ("Centre the Lows", "Mix Bus", bands ({
        Band { open, 130, -50, 12, 4, 10, 200 }.on (Channels::side) }));

    // vocals
    add ("De-Ess", "Vocals", bands ({
        Band { 5000, 10000, -32, 8, 5, 0.8f, 50 }.knee (4).look (1) }));
    add ("Tame Boxiness", "Vocals", bands ({
        Band { 250, 650, -20, 5, 3, 15, 150 }.knee (8) }));
    add ("Air Control", "Vocals", bands ({
        Band { 9000, open, -38, 5, 3, 2, 80 }.gain (2.5f) }));
    add ("Vocal Balance", "Vocals", bands ({
        Band { 110, 280, -19, 5, 3, 15, 150 }.knee (8),
        Band { 2000, 4500, -27, 4, 2.5f, 5, 90 }.knee (8),
        Band { 5200, 10000, -32, 7, 4, 1, 50 }.knee (4).look (1) }));

    // drums
    add ("Drum Bus Punch", "Drums", bands ({
        Band { open, 120, -20, 6, 3, 35, 90 }.gain (1.5f),
        Band { 120, 3500, -23, 5, 2.5f, 25, 100 }.gain (1),
        Band { 3500, open, -30, 5, 2.5f, 12, 70 }.gain (1) }));
    add ("Kick Weight", "Drums", bands ({
        Band { 45, 110, -18, 4, 2, 3, 90 }.mode (Mode::expandUp) }));
    add ("Calm Cymbals", "Drums", bands ({
        Band { 6000, open, -29, 6, 3, 3, 110 }.knee (8) }));
    add ("Shorter Room", "Drums", bands ({
        Band { 120, 900, -30, 8, 2, 1, 140 }.mode (Mode::expand),
        Band { 900, 12000, -33, 8, 2, 0.5f, 110 }.mode (Mode::expand) }));

    // bass
    add ("Even Bass", "Bass", bands ({
        Band { open, 140, -18, 8, 4, 15, 180 }.gain (3),
        Band { 140, 900, -19, 6, 3, 8, 120 }.gain (2) }));
    add ("Make Room for the Kick", "Bass", bands ({   // the kick on the side chain turns down the same range here
        Band { 35, 120, -27, 6, 4, 1.5f, 110 }.hears (Source::sidechain) }));

    // guitars
    add ("Acoustic Guitar", "Guitars", bands ({
        Band { 90, 260, -19, 5, 3, 15, 160 }.knee (8),
        Band { 3500, 8000, -30, 4, 2.5f, 2, 80 }.knee (8) }));
    add ("Smooth Electric Guitar", "Guitars", bands ({
        Band { 130, 320, -19, 4, 2.5f, 15, 140 }.knee (8),
        Band { 2300, 5200, -28, 5, 3, 3, 90 }.knee (8) }));

    // repair
    add ("Harsh Upper Mids", "Repair", bands ({
        Band { 2500, 5500, -30, 6, 4, 2, 70 }.knee (6).look (1) }));
    add ("Muddy Low Mids", "Repair", bands ({
        Band { 180, 480, -20, 5, 3, 20, 180 }.knee (8) }));
    add ("Quiet the Hiss", "Repair", bands ({
        Band { 5000, open, -52, 12, 2, 1, 220 }.mode (Mode::expand).knee (8) }));

    // creative: the upward modes
    add ("Lift the Detail", "Creative", bands ({
        Band { 180, 1500, -16, 5, 2, 15, 160 }.mode (Mode::compressUp),
        Band { 1500, 7000, -23, 6, 2, 8, 120 }.mode (Mode::compressUp) }, { { ids::outputGain, -1.0f } }));
    add ("Bring Up the Room", "Creative", bands ({
        Band { 150, 9000, -17, 9, 3, 2, 120 }.mode (Mode::compressUp) }, { { ids::outputGain, -1.0f } }));
    add ("Sparkle on the Hits", "Creative", bands ({
        Band { 5000, open, -29, 5, 2, 1, 70 }.mode (Mode::expandUp) }));
    add ("Loud and Close", "Creative", bands ({
        Band { open, 150, -17, 6, 2.5f, 20, 180 }.mode (Mode::compressUp),
        Band { 150, 2500, -13, 8, 2.5f, 10, 140 }.mode (Mode::compressUp),
        Band { 2500, open, -22, 8, 2.5f, 4, 90 }.mode (Mode::compressUp) }, { { ids::mix, 60.0f }, { ids::outputGain, -1.0f } }));
}

} // namespace stmb
