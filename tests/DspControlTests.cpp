#include "DspTools.h"
using namespace dsp;
using test::check;

// Solo, mute, bypass, mix, gains; and that nothing clicks while it is moved.

static test::Suite audition ("dsp solo mute bypass mix", []
{
    const double fs = 48000.0;
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (int q : { 0, 1 })
        {
            const auto label = name (phase, q) + ": ";
            auto level = [&] (const std::function<void (Rig&)>& set, double hz)
            {
                Rig r (fs);
                r.band (0, 100, 400);
                r.band (1, 400, 2000);
                r.band (2, 5000, 10000);
                r.s.slope = 1;
                set (r);
                r.prepare (phase, q);
                return responseDb (r.impulse (r.latency() + 16000), hz, fs);
            };
            auto solo1 = [] (Rig& r) { r.s.bands[1].solo = true; };
            check (std::abs (level (solo1, 900)) < 0.8, label + "solo passes its own range: " + num (level (solo1, 900)));
            check (level (solo1, 100) < -45 && level (solo1, 8000) < -45, label + "solo silences the rest: " + num (level (solo1, 100)) + ", " + num (level (solo1, 8000)));
            auto solo2 = [] (Rig& r) { r.s.bands[0].solo = r.s.bands[1].solo = true; };
            check (std::abs (level (solo2, 400)) < 0.1, label + "two joined soloed bands are flat through their edge: " + num (level (solo2, 400)));
            auto mute1 = [] (Rig& r) { r.s.bands[1].mute = true; };
            check (level (mute1, 900) < -20, label + "mute silences its range: " + num (level (mute1, 900)));
            check (std::abs (level (mute1, 60)) < 0.3 && std::abs (level (mute1, 12000)) < 0.3, label + "mute leaves the rest: " + num (level (mute1, 60)) + ", " + num (level (mute1, 12000)));
            auto muteMix = [] (Rig& r) { r.s.bands[1].mute = true; r.s.mix = 0.2f; };
            check (level (muteMix, 900) < -20, label + "mute also silences the dry part");
            auto soloMute = [] (Rig& r) { r.s.bands[1].mute = r.s.bands[1].solo = true; };
            check (level (soloMute, 900) < -60 && level (soloMute, 5000) < -60, label + "the only soloed band muted = silence");
            auto off = [] (Rig& r) { r.s.bands[1].gainDb = 12; r.s.bands[1].bypass = true; };
            check (std::abs (level (off, 900)) < 0.001, label + "a bypassed band does nothing");
            auto mixed = [] (Rig& r) { r.s.bands[1].lowHz = 20; r.s.bands[1].highHz = 20000; r.s.bands[0].used = r.s.bands[2].used = false; r.s.bands[1].gainDb = 12; r.s.mix = 0.5f; };
            check (std::abs (level (mixed, 900) - toDb (0.5 + 0.5 * std::pow (10.0, 0.6))) < 0.01, label + "mix 50 % is half of each: " + num (level (mixed, 900)));
            auto gains = [] (Rig& r) { r.s.inputDb = 4; r.s.outputDb = -7; };
            check (std::abs (level (gains, 900) + 3.0) < 0.01, label + "input and output gain");

            Rig r (fs);
            r.band (0, 100, 9000).gainDb = 12;
            r.s.bands[0].lookaheadMs = 5;
            r.s.bands[0].solo = true;
            r.s.inputDb = 5; r.s.outputDb = 3; r.s.mix = 0.7f; r.s.bypass = true;
            r.prepare (phase, q);
            const auto x = both (noise (20000, 0.3, 9));
            check (nullDb (x.l, r.run (x).l, r.latency()) < -120, label + "bypass is the delayed input, untouched");
        }
});

namespace
{
    /** Everything above about 9 kHz (two notes far below it must leave nothing there). */
    Signal sharp (const Signal& x)
    {
        Signal y = x;
        for (int pass = 0; pass < 4; ++pass)
        {
            st::dsp::Svf f;
            f.prepare (48000.0, 1);
            f.setParameters (st::dsp::SvfMode::highPass, 9000.0, 0.7071);
            for (auto& v : y) v = f.processSample (0, v);
        }
        return y;
    }
}

static test::Suite clicks ("dsp no clicks", []
{
    // Two low notes; whatever is switched or moved, a click would show as a spike above 9 kHz. The control is the same
    // amount of gain change done by an ordinary 20 ms fade.
    const double fs = 48000.0;
    const int n = 72000;
    auto x = sine (110, fs, n, 0.35);
    const auto hi = sine (653, fs, n, 0.25);
    for (int i = 0; i < n; ++i) x[(size_t) i] += hi[(size_t) i];

    struct Change { const char* what; std::function<void (EngineSettings&, int)> set; };
    const std::vector<Change> changes {
        { "nothing", [] (EngineSettings&, int) {} },
        { "band on / off", [] (EngineSettings& s, int k) { s.bands[0].used = (k / 20) % 2 == 0; } },
        { "band bypass", [] (EngineSettings& s, int k) { s.bands[1].bypass = (k / 20) % 2 == 1; } },
        { "solo", [] (EngineSettings& s, int k) { s.bands[1].solo = (k / 20) % 2 == 1; } },
        { "mute", [] (EngineSettings& s, int k) { s.bands[0].mute = (k / 20) % 2 == 1; } },
        { "low edge jumps", [] (EngineSettings& s, int k) { s.bands[1].lowHz = (k / 20) % 2 ? 300.0f : 900.0f; } },
        { "edge opens", [] (EngineSettings& s, int k) { s.bands[0].lowHz = (k / 20) % 2 ? 20.0f : 60.0f; } },
        { "slope", [] (EngineSettings& s, int k) { s.slope = (k / 20) % 3; } },
        { "channels", [] (EngineSettings& s, int k) { s.bands[0].channels = (k / 20) % 5; } },
        { "mode", [] (EngineSettings& s, int k) { s.bands[0].mode = (k / 20) % 4; } },
        { "source", [] (EngineSettings& s, int k) { s.bands[0].source = (k / 20) % 4; } },
        { "gain jumps", [] (EngineSettings& s, int k) { s.bands[0].gainDb = (k / 20) % 2 ? 12.0f : -12.0f; } },
        { "threshold jumps", [] (EngineSettings& s, int k) { s.bands[0].thresholdDb = (k / 20) % 2 ? -50.0f : 0.0f; } },
        { "range and ratio", [] (EngineSettings& s, int k) { s.bands[0].rangeDb = (k / 20) % 2 ? 2.0f : 30.0f; s.bands[0].ratio = (k / 20) % 2 ? 1.0f : 100.0f; } },
        { "auto release", [] (EngineSettings& s, int k) { s.bands[0].autoRelease = (k / 20) % 2 == 1; } },
        { "link", [] (EngineSettings& s, int k) { s.bands[0].link = (k / 20) % 2 ? 0.0f : 1.0f; } },
        { "mix", [] (EngineSettings& s, int k) { s.mix = (k / 20) % 2 ? 0.0f : 1.0f; } },
        { "bypass", [] (EngineSettings& s, int k) { s.bypass = (k / 20) % 2 == 1; } },
        { "in and out", [] (EngineSettings& s, int k) { s.inputDb = (k / 20) % 2 ? 12.0f : -6.0f; s.outputDb = (k / 20) % 2 ? -12.0f : 6.0f; } },
    };
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (int q : { 0, 1, 2 })                    // q = 2: no oversampling, but the quickest attack and release
        {
            const bool quick = q == 2;
            double control = 0;
            juce::String line;
            for (auto& c : changes)
            {
                Rig r (fs);
                for (int b = 0; b < 2; ++b)
                {
                    auto& s = r.band (b, b == 0 ? 60.0f : 400.0f, b == 0 ? 400.0f : 4000.0f);
                    s.rangeDb = 12; s.thresholdDb = -30; s.attackMs = quick ? 0.05f : 10.0f; s.releaseMs = quick ? 5.0f : 100.0f; s.gainDb = 4;
                }
                r.prepare (phase, quick ? 0 : q);
                const auto y = r.run (both (x), [&] (int at) { c.set (r.s, at / 64); });
                const auto h = sharp (y.l);
                double worst = 0;
                for (int i = r.latency() + 6000; i < n; ++i) worst = std::max (worst, (double) std::abs (h[(size_t) i]));
                line << (line.isEmpty() ? "" : ", ") << c.what << " " << num (toDb (worst), 1);
                if (juce::String (c.what) == "nothing") control = worst;
                check (worst < 0.001 + control, name (phase, q) + ", " + c.what + ": " + num (toDb (worst)) + " dBFS above 9 kHz");
            }
            std::cout << "  " << name (phase, q) << (quick ? " quick: " : ": ") << line << std::endl;
        }
});

static test::Suite lookaheadChange ("dsp lookahead change", []
{
    // the delay itself changes, so the tone must slide from one delay to the other: no step bigger than the tone's own
    const double fs = 48000.0;
    const int n = 48000;
    const auto x = sine (200, fs, n, 0.5);
    for (auto phase : { Phase::zeroLatency, Phase::linear })
    {
        Rig r (fs);
        r.band (0, 100, 1000).gainDb = 3;
        r.prepare (phase);
        const auto y = r.run (both (x), [&] (int at) { r.s.bands[0].lookaheadMs = (at / 6400) % 2 ? 7.0f : 0.0f; });
        double step = 0, plain = 0;
        for (int i = r.latency() + 2000; i < n; ++i) step = std::max (step, (double) std::abs (y.l[(size_t) i] - y.l[(size_t) i - 1]));
        for (int i = 1; i < n; ++i) plain = std::max (plain, 1.42 * (double) std::abs (x[(size_t) i] - x[(size_t) i - 1]));
        check (step < 1.5 * plain, juce::String (name (phase)) + ": biggest step " + num (step, 4) + ", the tone's own " + num (plain, 4));
    }
});
