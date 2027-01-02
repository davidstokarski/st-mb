#include "DspTools.h"
#if JUCE_MAC
 #include <pthread.h>
 // libmalloc calls this for every allocation of the process
 extern "C" void (*malloc_logger) (uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t);
#endif
using namespace dsp;
using test::check;

// Wild settings, odd inputs, odd block sizes, allocation, CPU.

namespace
{
    EngineSettings wild (std::mt19937& g, bool big)
    {
        auto u = [&g] (double a, double b) { return (float) std::uniform_real_distribution<double> (a, b) (g); };
        auto pick = [&g] (int n) { return (int) (g() % (unsigned) n); };
        EngineSettings s;
        for (auto& b : s.bands)
        {
            b.used = pick (5) != 0; b.bypass = pick (8) == 0; b.solo = pick (12) == 0; b.mute = pick (12) == 0;
            b.lowHz = 20.0f * std::pow (1000.0f, u (0, 0.97));
            b.highHz = pick (6) == 0 ? 20000.0f : std::min (20000.0f, b.lowHz * u (1.12, 12));
            b.mode = pick (4); b.thresholdDb = u (-60, 0); b.rangeDb = u (0, big ? 36 : 6); b.ratio = pick (4) == 0 ? 100.0f : u (1, 20); b.kneeDb = u (0, 36);
            b.attackMs = pick (2) ? 0.05f : u (0.05, 250); b.releaseMs = pick (2) ? 5.0f : u (5, 2500); b.autoRelease = pick (2) == 0;
            b.lookaheadMs = pick (3) ? 0.0f : u (0, 20); b.gainDb = u (big ? -24 : -3, big ? 24 : 3); b.link = u (0, 1);
            b.channels = pick (5); b.source = pick (4); b.scLowHz = u (20, 4000); b.scHighHz = b.scLowHz * u (1.12, 20);
        }
        s.inputDb = u (-24, 12); s.outputDb = u (-24, 12); s.mix = u (0, 1); s.slope = pick (3); s.bypass = pick (20) == 0;
        return s;
    }

    void storm (double fs, Phase phase, int q, int block, unsigned seed)
    {
        std::mt19937 g (seed);
        Rig r (fs);
        r.block = block;
        r.s = wild (g, false);
        r.prepare (phase, q);
        const int n = (int) (fs * (phase == Phase::linear ? 0.5 : 0.8));
        Pair x { noise (n, 0.5, seed), noise (n, 0.5, seed + 1) };
        for (size_t i = 0; i < x.size(); i += 5000) x.l[i] = 1.0f;
        bool finite = true;
        double peak = 0;
        int last = -1;
        const int every = 64 + (int) (seed % 5) * 200;
        const auto y = r.run (x, [&] (int at) { if (at / every != last) { last = at / every; r.s = wild (g, false); r.s.delta = last % 4 == 3; r.s.bands[0].releaseMs = last % 3 == 0 ? 0.1f : r.s.bands[0].releaseMs; } }, &x);
        for (size_t i = 0; i < y.size(); ++i) { finite = finite && std::isfinite (y.l[i]) && std::isfinite (y.r[i]); peak = std::max (peak, (double) std::max (std::abs (y.l[i]), std::abs (y.r[i]))); }
        // 8 overlapping bands of up to +9 dB and +24 dB of in and out gain: +96 dB is what the settings can ask for
        const auto label = juce::String (name (phase, q)) + " " + num (fs, 0) + " block " + juce::String (block) + " seed " + juce::String ((int) seed);
        check (finite && peak < 60000.0, label + ": peak " + num (toDb (peak)) + " dB");

        // afterwards it is as good as new: silence decays, and the same settings give the same sound as a fresh engine
        Rig fresh (fs);
        for (int b = 0; b < 3; ++b) { auto& s = fresh.band (b, 150.0f * std::pow (4.0f, (float) b), 600.0f * std::pow (4.0f, (float) b)); s.rangeDb = 12; s.releaseMs = 20; s.gainDb = 3; }
        r.s = fresh.s;
        fresh.block = block;
        fresh.prepare (phase, q);
        const Pair quiet { Signal ((size_t) (fs * 1.2), 0.0f), Signal ((size_t) (fs * 1.2), 0.0f) };
        const auto tail = r.run (quiet, {}, &quiet);
        check (rms (tail.l, (int) tail.size() - 1000, (int) tail.size()) < 1.0e-6, label + ": silence after the storm");
        fresh.run (quiet, {}, &quiet);
        const auto z = noise ((int) (fs * 0.4), 0.3, 77);
        // (the peak detector counts its blocks from another moment, so moving gains differ by about 0.01 dB)
        const double moving = nullDb (r.run (both (z)).l, fresh.run (both (z)).l, 0);
        check (moving < -50.0, label + ": recovers to a fresh engine's sound (" + num (moving) + " dB)");
        for (auto* rig : { &r, &fresh }) { for (auto& b : rig->s.bands) b.rangeDb = 0; rig->run (quiet, {}, &quiet); }
        const double still = nullDb (r.run (both (z)).l, fresh.run (both (z)).l, 0);
        check (still < -100.0, label + ": with still gains too (" + num (still) + " dB)");
    }
}

static test::Suite stormZeroA ("dsp storm zero a", [] { for (int b : { 1, 7, 63, 64 }) for (double fs : { 44100.0, 48000.0 }) for (int q = 0; q < 3; ++q) storm (fs, Phase::zeroLatency, q, b, (unsigned) (b * 10 + q)); });
static test::Suite stormZeroB ("dsp storm zero b", [] { for (int b : { 1, 7, 63, 64 }) for (double fs : { 96000.0, 192000.0 }) for (int q = 0; q < 2; ++q) storm (fs, Phase::zeroLatency, q, b, (unsigned) (b * 10 + q + 5)); });
static test::Suite stormLinearA ("dsp storm linear a", [] { for (int b : { 1, 7, 63, 64 }) for (int q : { 0, 2 }) storm (b < 10 ? 44100.0 : 48000.0, Phase::linear, q, b, (unsigned) (b * 10 + q)); });
static test::Suite stormLinearB ("dsp storm linear b", [] { for (int b : { 7, 64 }) for (double fs : { 96000.0, 192000.0 }) storm (fs, Phase::linear, 0, b, (unsigned) (b * 10)); });

static test::Suite odd ("dsp odd input", []
{
    for (auto phase : { Phase::zeroLatency, Phase::linear })
    {
        std::mt19937 g (3);
        Rig r;
        for (int b = 0; b < 8; ++b) { auto& s = r.band (b, 30.0f * std::pow (2.2f, (float) b), 60.0f * std::pow (2.2f, (float) b)); s.mode = b % 4; s.gainDb = 24; s.rangeDb = 36; }
        r.prepare (phase);
        auto run = [&] (float v, bool alternate)
        {
            Signal s (20000);
            for (size_t i = 0; i < s.size(); ++i) s[i] = alternate && (i & 1) ? -v : v;
            const auto y = r.run (both (s));
            for (auto o : y.l) if (! std::isfinite (o)) return false;
            return true;
        };
        for (float v : { 0.0f, 1.0e-39f, 1.0e-30f, 1.0f, 1.0e10f, 3.0e38f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), 0.0f })
            check (run (v, false) && run (v, true), juce::String (name (phase)) + ": finite for input " + juce::String (v));
        // and it comes back
        const auto y = r.run (both (sine (1000, 48000, 96000, 0.1)));
        check (rms (y.l, 80000, 96000) > 0.01 && rms (y.l, 80000, 96000) < 100.0, juce::String (name (phase)) + ": sound again after garbage");
    }
});

static test::Suite blocks ("dsp block size", []
{
    for (auto phase : { Phase::zeroLatency, Phase::linear })
    {
        const auto x = both (noise (24000, 0.4, 8));
        Pair ref;
        for (int block : { 64, 1, 7, 63, 512 })
        {
            Rig r;
            r.block = block;
            for (int b = 0; b < 3; ++b) { auto& s = r.band (b, 150.0f * std::pow (4.0f, (float) b), 600.0f * std::pow (4.0f, (float) b)); s.rangeDb = 12; s.attackMs = 3; s.lookaheadMs = (float) b; }
            r.prepare (phase);
            const auto y = r.run (x);
            if (block == 64) { ref = y; continue; }
            const double d = nullDb (ref.l, y.l, 0);
            check (d < -50.0, juce::String (name (phase)) + " block " + juce::String (block) + " sounds the same (" + num (d) + " dB)");
        }
    }
});

#if JUCE_MAC
namespace
{
    std::atomic<int> allocations { 0 };
    pthread_t watched;
    std::atomic<bool> watching { false };
    void onMalloc (uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t) { if (watching.load() && pthread_equal (pthread_self(), watched)) ++allocations; }
}

static test::Suite allocation ("dsp no allocation", []
{
    // the check itself sees an allocation
    watched = pthread_self();
    malloc_logger = onMalloc;
    watching = true;
    void* volatile something = std::malloc (1000);
    std::free (something);
    watching = false;
    check (allocations.load() > 0, "the check itself works");
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (int q = 0; q < 3; ++q)
        {
            std::mt19937 g (11);
            Rig r;
            r.engine.setOffline (false);                 // as live: the FIRs come from the worker thread
            r.prepare (phase, q);
            juce::AudioBuffer<float> b (2, 64);
            std::vector<EngineSettings> all;
            for (int i = 0; i < 60; ++i) { all.push_back (wild (g, true)); all.back().delta = i % 3 == 2; }
            allocations = 0;
            for (int i = 0; i < 3000; ++i)
            {
                for (int c = 0; c < 2; ++c) for (int k = 0; k < 64; ++k) b.setSample (c, k, std::sin (0.1f * (float) (k + i * 64)));
                watching = true;
                r.engine.setSettings (all[(size_t) (i / 50)]);
                r.engine.process (b, i % 3 == 0 ? nullptr : &b, 64);
                if (i == 1500) r.engine.reset();
                watching = false;
                if (phase == Phase::linear && i % 25 == 0) juce::Thread::sleep (1);
            }
            check (allocations.load() == 0, juce::String (name (phase, q)) + ": " + juce::String (allocations.load()) + " allocations on the audio thread");
        }
    malloc_logger = nullptr;
});
#endif

static test::Suite worker ("dsp linear worker", []
{
    // live (not offline): a moved edge arrives within a fraction of a second
    Rig r;
    r.band (0, 1000, 4000).gainDb = -12;
    r.engine.setOffline (false);
    r.prepare (Phase::linear);
    const auto x = both (sine (500, 48000, 4800, 0.5));
    r.run (x); r.run (x);
    const auto a = r.run (x);
    r.s.bands[0].lowHz = 100;
    for (int i = 0; i < 8; ++i) { r.run (x); juce::Thread::sleep (25); }
    const auto b = r.run (x);
    const double before = toDb (rms (a.l, 0, 4800) / rms (x.l, 0, 4800)), after = toDb (rms (b.l, 0, 4800) / rms (x.l, 0, 4800));
    check (std::abs (before) < 0.1 && std::abs (after + 12.0) < 0.1, "a moved edge is heard: " + num (before) + " -> " + num (after));
});

static test::Suite cpu ("dsp cpu", []
{
    // music-like: pink-ish noise with beats, so that every band keeps moving
    auto measure = [] (double fs, Phase phase, int q, int slope, int bands, float attack, bool moving)
    {
        Rig r (fs);
        const float edges[] = { 20, 80, 200, 500, 1200, 3000, 7000, 12000, 20000 };
        for (int b = 0; b < bands; ++b) { auto& s = r.band (b, edges[b], edges[b + 1]); s.rangeDb = 12; s.thresholdDb = -40; s.attackMs = attack; s.releaseMs = 80; }
        r.s.slope = slope;
        r.engine.setOffline (false);
        r.prepare (phase, q);
        const int n = (int) fs * 2;
        auto x = both (noise (n, 0.6, 4));
        float a = 0;
        for (int i = 0; i < n; ++i) { a += 0.15f * (x.l[(size_t) i] - a); const float e = (float) std::exp (-std::fmod (i / fs, 0.25) / 0.06); x.l[(size_t) i] = a * e; x.r[(size_t) i] = a * e * 0.9f; }
        const auto t = juce::Time::getMillisecondCounterHiRes();
        r.run (x, [&] (int at) { if (moving) r.s.bands[2].highHz = r.s.bands[3].lowHz = 500.0f + 200.0f * (float) std::sin (at * 0.0001); });
        return (juce::Time::getMillisecondCounterHiRes() - t) / 2000.0 * 100.0;
    };
    auto best = [&] (auto... a) { double m = 1.0e9; for (int i = 0; i < 3; ++i) m = std::min (m, measure (a...)); return m; };
    struct Case { const char* what; double fs; Phase phase; int q, slope, bands; float attack; bool moving; double limit; };
    for (auto c : { Case { "zero latency, 8 bands, 24 dB", 48000, Phase::zeroLatency, 0, 1, 8, 5, false, 5.0 },
                    Case { "zero latency, 8 bands, 48 dB", 48000, Phase::zeroLatency, 0, 2, 8, 5, false, 6.0 },
                    Case { "zero latency, 8 bands, 48 dB, fastest attack, edge moving", 48000, Phase::zeroLatency, 0, 2, 8, 0.05f, true, 10.0 },
                    Case { "zero latency, 4 bands, 24 dB", 48000, Phase::zeroLatency, 0, 1, 4, 5, false, 5.0 },
                    Case { "zero latency 2x, 8 bands", 48000, Phase::zeroLatency, 1, 1, 8, 5, false, 10.0 },
                    Case { "zero latency 4x, 8 bands", 48000, Phase::zeroLatency, 2, 1, 8, 5, false, 15.0 },
                    Case { "linear phase, 8 bands", 48000, Phase::linear, 0, 1, 8, 5, false, 8.0 },
                    Case { "linear phase, 8 bands, edge moving", 48000, Phase::linear, 0, 1, 8, 5, true, 12.0 },
                    Case { "linear phase 4x, 8 bands", 48000, Phase::linear, 2, 1, 8, 5, false, 20.0 },
                    Case { "zero latency, 8 bands, 192 kHz", 192000, Phase::zeroLatency, 0, 1, 8, 5, false, 20.0 } })
    {
        const double p = best (c.fs, c.phase, c.q, c.slope, c.bands, c.attack, c.moving);
        std::cout << "  " << c.what << ": " << num (p) << " % of one core" << std::endl;
        check (p < c.limit, juce::String (c.what) + " costs " + num (p) + " %");
    }

    // linear phase works in bursts (one FFT partition at a time): the longest single chunk of 64 samples counts too
    for (int q : { 0, 2 })
        for (double fs : { 48000.0, 192000.0 })
        {
            Rig r (fs);
            for (int b = 0; b < 8; ++b) { auto& s = r.band (b, 20.0f * std::pow (2.37f, (float) b), 20.0f * std::pow (2.37f, (float) b + 1)); s.rangeDb = 12; s.thresholdDb = -50; }
            r.engine.setOffline (false);
            const auto t = juce::Time::getMillisecondCounterHiRes();
            r.prepare (Phase::linear, q);
            const double ready = (juce::Time::getMillisecondCounterHiRes() - t);
            const auto x = both (noise (64 * 3000, 0.3, 6));
            double longest = 1.0e9;
            for (int pass = 0; pass < 3; ++pass)
            {
                double most = 0, last = juce::Time::getMillisecondCounterHiRes();
                r.run (x, [&] (int) { const double now = juce::Time::getMillisecondCounterHiRes(); most = std::max (most, now - last); last = now; });
                longest = std::min (longest, most);
            }
            const double room = 64000.0 / fs;
            std::cout << "  " << name (Phase::linear, q) << " " << num (fs, 0) << ": longest chunk of 64 " << num (longest, 3) << " ms of " << num (room, 3) << ", prepared in " << num (ready, 0) << " ms" << std::endl;
            if (fs < 50000.0) check (longest < 0.6 * room, "the longest chunk leaves room");
        }
});
