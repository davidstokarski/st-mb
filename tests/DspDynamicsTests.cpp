#include "DspTools.h"
using namespace dsp;
using test::check;

// The detector: static curve, times, link, components, sources, lookahead, meters.

namespace
{
    BandSettings& comp (Rig& r, float lo = 300, float hi = 6000)
    {
        auto& b = r.band (0, lo, hi);
        b.rangeDb = 36.0f; b.ratio = 4.0f; b.kneeDb = 0.0f; b.thresholdDb = -30.0f; b.attackMs = 5.0f; b.releaseMs = 50.0f;
        r.s.slope = 2;
        return b;
    }
    /** Gain over time: output level / input level in windows of one period of the test tone. */
    std::vector<double> gainTrace (const Signal& in, const Signal& out, int delay, int window)
    {
        std::vector<double> g;
        for (int at = 0; at + delay + window <= (int) out.size(); at += window)
            g.push_back (toDb (rms (out, at + delay, at + delay + window) / std::max (1.0e-9, rms (in, at, at + window))));
        return g;
    }
}

static test::Suite steady ("dsp steady state", []
{
    const double fs = 48000.0;
    const int n = 48000;
    double worst = 0, worstMeter = 0;
    int cases = 0;
    for (int mode = 0; mode < 4; ++mode)
        for (float ratio : { 1.5f, 4.0f, 100.0f })
            for (float knee : { 0.0f, 12.0f })
                for (float range : { 6.0f, 24.0f })
                    for (float level : { -50.0f, -32.0f, -27.0f, -12.0f, 0.0f })
                        for (auto phase : { Phase::zeroLatency, Phase::linear })
                        {
                            if (phase == Phase::linear && (! juce::exactlyEqual (ratio, 4.0f) || knee < 1.0f)) continue;
                            Rig r (fs);
                            auto& b = comp (r);
                            b.mode = mode; b.ratio = ratio; b.kneeDb = knee; b.rangeDb = range;
                            b.autoRelease = cases % 3 == 0;
                            if (b.autoRelease) b.releaseMs = 15.0f;
                            b.gainDb = cases % 2 == 0 ? 2.0f : 0.0f;
                            r.prepare (phase);
                            const auto x = both (sine (1234.0, fs, n, st::dsp::dbToGain (level)));
                            const auto y = r.run (x);
                            const double want = Engine::staticGainDb (level, b);
                            const double got = toDb (rms (y.l, n - 4800, n) / rms (x.l, n - 4800, n)) - b.gainDb;
                            worst = std::max (worst, std::abs (got - want));
                            worstMeter = std::max (worstMeter, (double) std::abs (r.meter (0) - (float) want));
                            check (std::abs (got - want) < 0.15 && std::abs (r.meter (0) - want) < 0.15,
                                   juce::String (name (phase)) + " mode " + juce::String (mode) + " ratio " + num (ratio, 1) + " knee " + num (knee, 0) + " range " + num (range, 0) + " level " + num (level, 0)
                                   + ": heard " + num (got) + ", meter " + num (r.meter (0)) + ", static " + num (want));
                            ++cases;
                        }
    std::cout << "  " << cases << " cases, worst " << num (worst, 3) << " dB in the sound, " << num (worstMeter, 3) << " dB in the meter" << std::endl;

    // the curve itself
    BandSettings b;
    b.thresholdDb = -20; b.ratio = 4; b.kneeDb = 0; b.rangeDb = 36;
    check (std::abs (Engine::staticGainDb (-8, b) + 9.0f) < 0.01f, "compress 4:1, 12 dB over = -9 dB");
    b.mode = (int) Mode::expandUp; b.ratio = 2;
    check (std::abs (Engine::staticGainDb (-8, b) - 12.0f) < 0.01f, "expand up 1:2, 12 dB over = +12 dB");
    b.mode = (int) Mode::expand;
    check (std::abs (Engine::staticGainDb (-32, b) + 12.0f) < 0.01f, "expand 1:2, 12 dB under = -12 dB");
    b.mode = (int) Mode::compressUp; b.ratio = 100;
    check (std::abs (Engine::staticGainDb (-32, b) - 12.0f) < 0.01f, "compress up to the threshold, 12 dB under = +12 dB");
    check (Engine::staticGainDb (-100, b) < 0.01f, "silence is not lifted");
    for (int m = 0; m < 4; ++m)
        for (float range : { 0.0f, 0.5f, 3.0f, 36.0f })
        {
            b.mode = m; b.rangeDb = range; b.ratio = 100; b.kneeDb = 10;
            float big = 0, last = Engine::staticGainDb (-120, b), jump = 0;
            for (float l = -120; l <= 12; l += 0.01f) { const float g = Engine::staticGainDb (l, b); big = std::max (big, std::abs (g)); jump = std::max (jump, std::abs (g - last)); last = g; }
            check (big <= range + 1.0e-4f && jump < 1.1f, "range " + num (range, 1) + " holds in mode " + juce::String (m) + " and the curve has no step");
        }
});

static test::Suite lowNotes ("dsp steady on low notes", []
{
    // a low note must not modulate its own gain (distortion), and still land on the curve
    for (double hz : { 45.0, 60.0, 100.0 })
    {
        const int n = 96000;
        Rig r;
        auto& b = comp (r, 30, 200);
        b.thresholdDb = -30; b.rangeDb = 36; b.attackMs = 1.0f; b.releaseMs = 20.0f;
        r.prepare();
        const auto x = both (sine (hz, 48000.0, n, 0.5));
        const auto y = r.run (x);
        Signal tail (y.l.end() - 48000, y.l.end());
        const double base = responseDb (tail, hz, 48000.0);
        double harmonics = 0;
        for (int k = 2; k < 8; ++k) harmonics += std::pow (10.0, responseDb (tail, hz * k, 48000.0) / 10.0);
        const double thd = 10.0 * std::log10 (harmonics) - base;
        std::cout << "  " << hz << " Hz, 1 ms / 20 ms, " << num (r.meter (0)) << " dB: distortion " << num (thd) << " dB" << std::endl;
        check (thd < -60.0, "low note distortion");
    }
});

static test::Suite times ("dsp attack and release", []
{
    const double fs = 48000.0, hz = 3000.0;
    const int period = 16;
    auto reach = [&] (const std::vector<double>& g, int from, double start, double goal, double part)
    {
        for (int i = from; i < (int) g.size(); ++i)
            if ((g[(size_t) i] - start) / (goal - start) >= part) return (i - from + 0.5) * period / fs * 1000.0;
        return 1.0e9;
    };
    for (int mode : { 0, 1, 2, 3 })
        for (float attack : { 0.5f, 10.0f, 80.0f })
            for (float release : { 30.0f, 200.0f })
            {
                Rig r (fs);
                auto& b = comp (r, 1000, 9000);
                b.mode = mode; b.attackMs = attack; b.releaseMs = release; b.ratio = 2.0f; b.rangeDb = 20.0f;
                const bool below = mode == 1 || mode == 2;
                b.thresholdDb = below ? -20.0f : -40.0f;
                r.prepare();
                const int hold = 48000, n = 3 * hold;
                auto x = sine (hz, fs, n, 1.0, 0.0);
                const float quiet = below ? -38.0f : -44.0f, loud = -20.0f;
                for (int i = 0; i < n; ++i) x[(size_t) i] *= st::dsp::dbToGain (i >= hold && i < 2 * hold ? loud : quiet);
                const auto y = r.run (both (x));
                const auto g = gainTrace (x, y.l, 0, period);
                const double gq = Engine::staticGainDb (quiet, b), gl = Engine::staticGainDb (loud, b);
                const double at = reach (g, hold / period, gq, gl, 0.632), rt = 4.0 + reach (g, 2 * hold / period + 12, gl, gq, 0.632);   // 4 ms later: the filters ring on from the loud part first
                // the detector holds a peak for 1 ms, its filter and the tone's first peak take a little too
                check (at > attack * 0.9 - 0.4 && at < attack * 1.12 + 0.6, "mode " + juce::String (mode) + " attack " + num (attack, 1) + " ms measured " + num (at) + " ms");
                check (rt > release * 0.9 && rt < release * 1.1 + 2.5, "mode " + juce::String (mode) + " release " + num (release, 0) + " ms measured " + num (rt) + " ms");
                if (mode == 0) std::cout << "  attack " << attack << " -> " << num (at) << " ms, release " << release << " -> " << num (rt) << " ms" << std::endl;
            }

    // auto release: quick after a short peak, slow after a long one
    double recovered[2];
    int k = 0;
    for (double length : { 0.02, 3.0 })
    {
        Rig r (fs);
        auto& b = comp (r, 1000, 9000);
        b.attackMs = 1; b.releaseMs = 200; b.autoRelease = true; b.ratio = 4; b.thresholdDb = -40;
        r.prepare();
        const int start = 4800, end = start + (int) (length * fs), n = end + 96000;
        auto x = sine (hz, fs, n, 1.0, 0.0);
        for (int i = 0; i < n; ++i) x[(size_t) i] *= st::dsp::dbToGain (i >= start && i < end ? -10.0f : -44.0f);
        const auto g = gainTrace (x, r.run (both (x)).l, 0, period);
        const double deep = g[(size_t) (end / period - 1)];
        recovered[k++] = 4.0 + reach (g, end / period + 12, deep, 0.0, 0.632);
    }
    std::cout << "  auto release (200 ms): back after " << num (recovered[0]) << " ms from a short peak, " << num (recovered[1]) << " ms from 3 s of compression" << std::endl;
    check (recovered[0] < 100.0 && recovered[1] > 350.0, "auto release depends on the programme");
});

static test::Suite componentsSuite ("dsp components and link", []
{
    const double fs = 48000.0;
    const int n = 24000;
    // ---- link: loud left, quiet right
    for (float link : { 0.0f, 0.5f, 1.0f })
    {
        Rig r;
        comp (r).link = link;
        r.prepare();
        const Pair x { sine (1000, fs, n, 0.5), sine (1000, fs, n, 0.01, 1.2) };
        const auto y = r.run (x);
        const double gl = toDb (rms (y.l, n / 2, n) / rms (x.l, n / 2, n)), gr = toDb (rms (y.r, n / 2, n) / rms (x.r, n / 2, n));
        const double wantR = Engine::staticGainDb ((float) toDb (0.01 + link * 0.49), r.s.bands[0]), wantL = Engine::staticGainDb ((float) toDb (0.5), r.s.bands[0]);
        check (std::abs (gl - wantL) < 0.15 && std::abs (gr - wantR) < 0.15, "link " + num (link, 1) + ": left " + num (gl) + " (" + num (wantL) + "), right " + num (gr) + " (" + num (wantR) + ")");
    }
    // ---- only the chosen component is heard and changed
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (int ch = 1; ch < 5; ++ch)
            for (bool dynamic : { false, true })
            {
                Rig r;
                auto& b = comp (r);
                b.channels = ch;
                if (! dynamic) { b.rangeDb = 0; b.gainDb = -6; }
                r.prepare (phase);
                // independent tones: mid 900 Hz, side 1300 Hz (or left / right), the other one louder
                const bool ms = ch < 3;
                const bool firstOne = ch == (int) Channels::mid || ch == (int) Channels::left;
                const auto a = sine (900, fs, n, firstOne ? 0.1 : 0.6), c = sine (1300, fs, n, firstOne ? 0.6 : 0.1);
                Pair x { a, c };
                if (ms) for (size_t i = 0; i < x.size(); ++i) { x.l[i] = a[i] + c[i]; x.r[i] = a[i] - c[i]; }
                const auto y = r.run (x);
                Pair z = y;
                if (ms) for (size_t i = 0; i < z.size(); ++i) { z.l[i] = 0.5f * (y.l[i] + y.r[i]); z.r[i] = 0.5f * (y.l[i] - y.r[i]); }
                const double ga = toDb (rms (z.l, n / 2, n) / rms (a, n / 2, n)), gc = toDb (rms (z.r, n / 2, n) / rms (c, n / 2, n));
                const double want = dynamic ? Engine::staticGainDb (-20.0f, b) : -6.0;
                check (std::abs ((firstOne ? ga : gc) - want) < 0.15, juce::String (name (phase)) + " component " + juce::String (ch) + " changes by " + num (firstOne ? ga : gc) + ", expected " + num (want));
                check (std::abs (firstOne ? gc : ga) < 0.01, juce::String (name (phase)) + " component " + juce::String (ch) + " leaves the other alone: " + num (firstOne ? gc : ga, 4));
            }
    // ---- mono
    Rig mono (fs, 1);
    comp (mono).channels = (int) Channels::side;
    mono.prepare();
    const auto x = both (sine (1000, fs, n, 0.5));
    check (nullDb (x.l, mono.run (x).l, 0) < -100 && std::abs (mono.meter (0)) < 1.0e-6f, "a mono signal has no side");
    Rig mono2 (fs, 1);
    comp (mono2).channels = (int) Channels::mid;
    mono2.prepare();
    check (toDb (rms (mono2.run (x).l, n / 2, n) / rms (x.l, n / 2, n)) < -10, "mid works on a mono signal");
});

static test::Suite sources ("dsp sources", []
{
    const double fs = 48000.0;
    const int n = 24000;
    auto run = [&] (int source, const Pair* side, double inHz, float scLow, float scHigh, int ch = 0)
    {
        Rig r;
        auto& b = comp (r);
        b.source = source; b.scLowHz = scLow; b.scHighHz = scHigh; b.channels = ch;
        r.prepare();
        const auto tone = sine (1000, fs, n, 0.005), key = sine (inHz, fs, n, 0.5);
        Pair x = both (tone);
        for (size_t i = 0; i < x.size(); ++i) { x.l[i] += key[i]; x.r[i] += key[i]; }
        r.run (x, {}, side);
        return (double) r.meter (0);
    };
    const float key = (float) toDb (0.5);
    Rig ref; const auto full = Engine::staticGainDb (key, comp (ref));
    check (std::abs (run (0, nullptr, 2000, 60, 120) - full) < 0.2, "band: hears its own range");
    check (std::abs (run (0, nullptr, 80, 60, 120)) < 0.5, "band: does not hear 80 Hz");
    check (std::abs (run (1, nullptr, 80, 60, 120) - full) < 0.3, "custom: hears 80 Hz");
    check (std::abs (run (1, nullptr, 2000, 60, 120)) < 0.1, "custom: does not hear its own range");
    const Pair sideHigh = both (sine (2000, fs, n, 0.5)), sideLow = both (sine (80, fs, n, 0.5)), sideMono { sine (2000, fs, n, 0.5), {} };
    check (std::abs (run (2, &sideHigh, 15000, 60, 120) - full) < 0.2, "side chain: own range");
    check (std::abs (run (2, &sideLow, 1500, 60, 120)) < 0.5, "side chain: not 80 Hz, not the input");
    check (std::abs (run (3, &sideLow, 1500, 60, 120) - full) < 0.3, "side chain custom: 80 Hz");
    check (std::abs (run (2, nullptr, 1500, 60, 120)) < 0.01, "no side chain connected: silence");
    check (std::abs (run (2, &sideMono, 15000, 60, 120, (int) Channels::side) - full) < 0.2, "a mono side chain is heard as it is");
});

static test::Suite lookahead ("dsp lookahead", []
{
    const double fs = 48000.0;
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (int q : { 0, 1, 2 })
            for (int which : { 0, 1 })
            {
                // two bands with their own lookahead; a burst switches on in one of them
                Rig r (fs);
                r.s.slope = 1;
                const float look[2] = { 2.0f, 10.0f };
                const float lo[2] = { 200, 3000 }, hi[2] = { 3000, 16000 };
                for (int b = 0; b < 2; ++b)
                {
                    auto& s = r.band (b, lo[b], hi[b]);
                    s.rangeDb = 20; s.thresholdDb = -12; s.ratio = 100; s.kneeDb = 0; s.attackMs = 0.05f; s.releaseMs = 500; s.lookaheadMs = look[b];
                }
                r.prepare (phase, q);
                const double hz = which == 0 ? 1200.0 : 8000.0;
                const int n = 48000, on = 20000;
                auto x = sine (hz, fs, n);
                for (int i = 0; i < n; ++i) x[(size_t) i] *= i < on ? 0.2f : 1.0f;
                const auto y = r.run (both (x));
                // gain of the output over 1 period windows before the burst arrives: where it starts to fall
                const int period = (int) std::lround (fs / hz), d = r.latency();
                int fell = 0;
                for (int at = on - 2000; at < on + 2000; at += 4)
                    if (toDb (rms (y.l, at + d, at + d + period) / rms (x, at, at + period)) < -3.0) { fell = at + period / 2; break; }
                const double ahead = (on - fell) / fs * 1000.0;
                // (linear phase rings a little before a burst, which blurs this measurement)
                check (std::abs (ahead - look[which]) < (phase == Phase::linear ? 0.5 : 0.35), juce::String (name (phase, q)) + " lookahead " + num (look[which], 1) + " ms: gain falls " + num (ahead) + " ms before the burst");
            }
});

static test::Suite rest ("dsp meters at rest", []
{
    const auto x = both (noise (20000, 0.5, 5));
    for (auto phase : { Phase::zeroLatency, Phase::linear })
    {
        Rig r;
        comp (r);
        r.prepare (phase);
        r.run (x);
        check (r.meter (0) < -3.0f && r.engine.meters[0].levelDb.load() > -20.0f, "a working band shows its change");
        check (juce::exactlyEqual (r.meter (1), 0.0f), "an unused band rests at 0");
        r.block = 64;
        const Pair one { Signal (64, 0.4f), Signal (64, 0.4f) };
        r.s.bypass = true;               r.run (one); check (juce::exactlyEqual (r.meter (0), 0.0f), "rests while the plug-in is bypassed");
        r.s.bypass = false;              r.run (one); check (r.meter (0) < -1.0f, "moves again");
        r.s.bands[0].bypass = true;      r.run (one); check (juce::exactlyEqual (r.meter (0), 0.0f), "rests while the band is bypassed");
        r.s.bands[0].bypass = false;     r.s.bands[0].used = false;
                                         r.run (one); check (juce::exactlyEqual (r.meter (0), 0.0f), "rests when the band is gone");
    }
});
