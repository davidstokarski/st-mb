#include "DspTools.h"
using namespace dsp;
using test::check;

// Delta and the release below 5 ms.

namespace
{
    /** Four bands that do four different things, one of them twice over another. */
    void setUp (Rig& r, bool gains)
    {
        r.s = {};
        const float edges[] = { 20, 200, 900, 4000, 20000 };
        for (int b = 0; b < 4; ++b)
        {
            auto& s = r.band (b, edges[b], b == 2 ? 6000.0f : edges[b + 1]);
            s.mode = b;
            s.channels = b == 1 ? (int) Channels::mid : b == 3 ? (int) Channels::right : (int) Channels::stereo;
            s.thresholdDb = -30.0f;  s.rangeDb = 10.0f;  s.attackMs = 2.0f;  s.releaseMs = 40.0f;  s.link = 0.5f;
            s.lookaheadMs = b == 0 ? 2.0f : 0.0f;
            s.gainDb = gains ? 6.0f - 3.0f * (float) b : 0.0f;
        }
        r.s.mix = 0.8f;
        r.s.inputDb = 2.0f;
        r.s.outputDb = gains ? -5.0f : 0.0f;
    }
    Pair hits (int n)
    {
        Pair x { noise (n, 0.4, 5), noise (n, 0.3, 6) };
        for (int i = 0; i < n; ++i) for (auto* s : { &x.l, &x.r }) (*s)[(size_t) i] *= i % 9600 < 3000 ? 1.0f : 0.1f;
        return x;
    }
    Pair difference (const Pair& a, const Pair& b)
    {
        Pair d = a;
        for (size_t i = 0; i < d.size(); ++i) { d.l[i] -= b.l[i]; d.r[i] -= b.r[i]; }
        return d;
    }
    double worst (const Pair& a, const Pair& b, int from)
    {
        double w = 0.0;
        for (size_t i = (size_t) from; i < a.size(); ++i) w = std::max (w, (double) std::max (std::abs (a.l[i] - b.l[i]), std::abs (a.r[i] - b.r[i])));
        return w;
    }
    /** The highest second difference: a jump stands out of a low sine. */
    double roughest (const Pair& a, int from)
    {
        double w = 0.0;
        for (size_t i = (size_t) from; i < a.size(); ++i) w = std::max (w, (double) std::abs (a.l[i] - 2.0f * a.l[i - 1] + a.l[i - 2]));
        return w;
    }
}

static test::Suite delta ("dsp delta", []
{
    const int n = 48000;
    const auto x = hits (n);
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (int q = 0; q < 3; ++q)
            for (int solo : { -1, 1 })
            {
                // what the dynamics take away = the sound without them minus the sound with them, both without the bands' Gain and Out
                auto render = [&] (bool gains, bool dynamics, bool listens)
                {
                    Rig r;
                    setUp (r, gains);
                    if (! dynamics) for (auto& b : r.s.bands) b.rangeDb = 0.0f;
                    if (solo >= 0) r.s.bands[(size_t) solo].solo = true;
                    r.s.delta = listens;
                    r.prepare (phase, q);
                    return r.run (x);
                };
                const auto want = difference (render (false, false, false), render (false, true, false)), got = render (true, true, true);
                const double off = worst (got, want, 12000), level = rms (got.l, 12000, n);
                check (off < 3.0e-5 && level > 1.0e-3, juce::String (name (phase, q)) + (solo >= 0 ? ", soloed" : "") + ": Delta is what the dynamics take away (off by " + num (off, 7) + ", level " + num (toDb (level), 1) + " dB)");
            }

    for (auto phase : { Phase::zeroLatency, Phase::linear })
    {
        Rig r;
        setUp (r, true);
        for (auto& b : r.s.bands) b.rangeDb = 0.0f;
        r.s.delta = true;
        r.prepare (phase, 0);
        const auto y = r.run (x);
        check (toDb (rms (y.l, 12000, n)) < -110.0, juce::String (name (phase)) + ": silent when no band does anything, whatever its Gain (" + num (toDb (rms (y.l, 12000, n)), 1) + " dB)");

        Rig b;
        setUp (b, true);
        b.s.delta = b.s.bypass = true;
        b.prepare (phase, 1);
        check (nullDb (x.l, b.run (x).l, b.latency(), 2000) < -120.0, juce::String (name (phase)) + ": bypass wins over it");
    }

    // it fades in and out, and leaves nothing behind
    const auto low = both (sine (60.0, 48000.0, 2 * n, 0.5));
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (int q : { 0, 1 })
        {
            Rig plain, heard;
            for (auto* r : { &plain, &heard }) { setUp (*r, true); r->prepare (phase, q); }
            const auto was = plain.run (low);
            const auto now = heard.run (low, [&] (int at) { heard.s.delta = at >= 64 * 400 && at < 64 * 700; });
            const double smooth = roughest (was, 64 * 300), moved = roughest (now, 64 * 300);
            check (moved < smooth + 1.0e-3, juce::String (name (phase, q)) + ": no click when it is switched (" + num (moved, 6) + ", " + num (smooth, 6) + " without)");
            const double left = worst (now, was, 64 * 700 + n / 2);
            check (left <= 0.0, juce::String (name (phase, q)) + ": after listening everything is as if nobody had, to the last bit (" + num (left, 9) + ")");
        }
});

static test::Suite fastRelease ("dsp release below 5 ms", []
{
    for (const bool automatic : { false, true })
    {
        double last = 1.0e9;
        for (float release : { 50.0f, 5.0f, 2.0f, 0.5f, 0.1f })
        {
            Rig r;
            auto& b = r.band (0, 1000, 20000);      // (a band holds a peak for half a period of its lowest note: 14 ms at 20 Hz)
            b.thresholdDb = -40.0f;  b.rangeDb = 20.0f;  b.attackMs = 1.0f;  b.releaseMs = release;  b.autoRelease = automatic;
            r.block = 8;
            r.prepare();
            const int hold = 2400, n = 48000;      // (short enough for the slow stage of Auto to stay out)
            auto x = sine (3000.0, 48000.0, n, 1.0, 0.0);
            for (int i = 0; i < n; ++i) x[(size_t) i] *= st::dsp::dbToGain (i < hold ? -10.0f : -50.0f);
            int back = n;
            r.run (both (x), [&] (int at) { if (at > hold && back == n && r.meter (0) > -2.0f) back = at - hold; });
            const double ms = back / 48.0;
            check (ms < last || (automatic && release > 2.0f), num (release, 1) + (automatic ? " ms with Auto" : " ms") + " lets go faster than the longer one (" + num (ms) + " after " + num (last) + " ms)");
            last = ms;
            std::cout << "  release " << release << (automatic ? " auto" : "") << " -> back after " << num (ms) << " ms" << std::endl;
        }
        check (last < 4.0, "0.1 ms is back within a few cycles (" + num (last) + " ms)");
    }
});

/** Everything that moves beside it: Delta stays what the dynamics take away, and the sound after it is as if nobody had listened. */
static test::Suite deltaMoves ("dsp delta while things move", []
{
    struct Case { double fs; int channels, block, quality; Phase phase; };
    static const char* const names[] = { "gain", "edges", "channels", "slope", "a band goes", "a band is bypassed", "solo", "lookahead", "mix" };
    for (auto& c : { Case { 48000, 2, 64, 0, Phase::zeroLatency }, { 44100, 1, 7, 1, Phase::zeroLatency }, { 48000, 2, 64, 0, Phase::linear } })
        for (int what = 0; what < (int) std::size (names); ++what)
        {
            const int n = (int) (c.fs * 1.5);
            Pair x { noise (n, 0.3, 5), noise (n, 0.25, 6) };
            for (int i = 0; i < n; ++i) for (auto* s : { &x.l, &x.r }) (*s)[(size_t) i] *= (float) (0.55 + 0.45 * std::sin (i * 20.0 / c.fs));
            if (c.channels == 1) std::fill (x.r.begin(), x.r.end(), 0.0f);      // (the engine doesn't touch it)
            enum Listens { never, always, sometimes };
            auto render = [&] (bool gains, bool dynamics, Listens listens)
            {
                Rig r (c.fs, c.channels);
                r.block = c.block;
                for (int b = 0; b < 3; ++b)
                {
                    auto& s = r.band (b, 100.0f * std::pow (5.0f, (float) b), 500.0f * std::pow (5.0f, (float) b));
                    s.mode = b;  s.thresholdDb = -35.0f;  s.rangeDb = dynamics ? 9.0f : 0.0f;  s.attackMs = 3.0f;  s.releaseMs = b == 1 ? 0.4f : 50.0f;  s.link = 0.5f;
                    s.gainDb = gains ? 8.0f * (float) (b - 1) : 0.0f;
                }
                r.s.outputDb = gains ? -6.0f : 0.0f;
                r.s.delta = listens == always;
                r.prepare (c.phase, c.quality);
                return r.run (x, [&] (int at)
                {
                    const double t = at / c.fs;
                    const bool now = t > 0.5 && t < 0.9;
                    auto& b = r.s.bands[1];
                    if (listens == sometimes) r.s.delta = std::fmod (t, 0.2) < 0.1 && t < 1.0;
                    if (what == 0 && gains) b.gainDb = (float) (12.0 * std::sin (t * 9.0));
                    if (what == 1) { b.lowHz = (float) (500.0 + 200.0 * std::sin (t * 9.0)); b.highHz = now ? 1800.0f : 2500.0f; }
                    if (what == 2) b.channels = (int) (now ? Channels::side : Channels::stereo);
                    if (what == 3) r.s.slope = now ? 2 : 1;
                    if (what == 4) b.used = ! now;
                    if (what == 5) b.bypass = now;
                    if (what == 6) b.solo = now;
                    if (what == 7) b.lookaheadMs = now ? 5.0f : 0.0f;
                    if (what == 8) r.s.mix = now ? 0.3f : 1.0f;
                });
            };
            const auto label = juce::String (name (c.phase, c.quality)) + ", " + names[what];
            const double off = worst (render (true, true, always), difference (render (false, false, never), render (false, true, never)), (int) (0.1 * c.fs));
            check (off < 1.0e-3, label + ": Delta is off by " + num (off, 6));
            const double left = worst (render (true, true, sometimes), render (true, true, never), (int) (1.35 * c.fs));
            check (left <= 0.0, label + ": listening on and off leaves " + num (left, 9));
        }
});
