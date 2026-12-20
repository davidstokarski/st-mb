#include "DspTools.h"
using namespace dsp;
using test::check;

// Nothing to do = nothing done; what is drawn (bandWeight / bandGainDb) is what is heard.

static test::Suite transparent ("dsp transparent", []
{
    const auto x = Pair { noise (30000, 0.5, 1), noise (30000, 0.5, 2) };
    double worst = -300.0;
    for (double fs : { 44100.0, 48000.0, 96000.0 })
        for (auto p : { Phase::zeroLatency, Phase::linear })
            for (int q = 0; q < 3; ++q)
                for (int bands : { 0, 4 })
                {
                    Rig r (fs);
                    const float edges[] = { 20, 110, 900, 5000, 20000 };
                    for (int b = 0; b < bands; ++b) r.band (b, edges[b], edges[b + 1]).lookaheadMs = (float) b;
                    r.prepare (p, q);
                    const auto y = r.run (x);
                    const double d = std::max (nullDb (x.l, y.l, r.latency()), nullDb (x.r, y.r, r.latency()));
                    worst = std::max (worst, d);
                    check (d < -100.0, juce::String ("null ") + name (p, q) + " " + num (fs, 0) + " bands " + juce::String (bands) + ": " + num (d) + " dB");
                }
    std::cout << "  worst null " << num (worst) << " dB" << std::endl;

    Rig mono (48000.0, 1);
    mono.band (0, 100, 1000);
    mono.prepare();
    check (nullDb (x.l, mono.run (x).l, 0) < -100.0 && mono.latency() == 0, "mono is transparent and has no latency");
});

static test::Suite latency ("dsp latency", []
{
    for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        for (auto p : { Phase::zeroLatency, Phase::linear })
            for (int q = 0; q < 3; ++q)
                for (float look : { 0.0f, 3.7f, 20.0f })
                {
                    Rig r (fs);
                    r.band (0, 100, 1000).lookaheadMs = look;
                    r.band (1, 1000, 3000).lookaheadMs = 0.5f * look;
                    r.band (2, 4000, 5000).lookaheadMs = 20.0f;
                    r.s.bands[2].bypass = true;                       // bypassed: does not count
                    r.s.bands[0].gainDb = 0.5f;                       // something runs through the filters
                    r.prepare (p, q);
                    const auto h = r.impulse (r.latency() + 4000);
                    int at = 0;
                    for (int i = 0; i < (int) h.size(); ++i) if (std::abs (h[(size_t) i]) > std::abs (h[(size_t) at])) at = i;
                    check (at == r.latency(), juce::String (name (p, q)) + " " + num (fs, 0) + " look " + num (look, 1) + ": measured " + juce::String (at) + ", reported " + juce::String (r.latency()));
                    check (r.latency() == r.engine.latencyFor (p, q, r.s), "latencyFor agrees");
                    if (fs < 50000.0 && look < 0.1f) std::cout << "  " << name (p, q) << " " << num (fs, 0) << ": " << r.latency() << " samples" << std::endl;
                }
});

namespace
{
    void compareResponse (Phase phase, int quality, double fs, float tolerance, float toleranceHigh)
    {
        struct Case { float lo, hi; };
        double worst = 0, worstHigh = 0;
        for (auto c : { Case { 200, 1200 }, Case { 60, 110 }, Case { 20, 300 }, Case { 2400, 20000 }, Case { 6000, 16000 }, Case { 1000, 1150 }, Case { 20, 20000 } })
            for (int slope = 0; slope < 3; ++slope)
                for (float gain : { 3.0f, -12.0f, 24.0f })
                {
                    Rig r (fs);
                    r.band (0, c.lo, c.hi).gainDb = gain;
                    r.s.slope = slope;
                    r.prepare (phase, quality);
                    const auto h = r.impulse (r.latency() + (phase == Phase::linear ? 8192 * 4 : 24000));
                    double bad = 0, badHigh = 0;
                    for (double f = 25.0; f < 20000.0; f *= 1.19)
                    {
                        const double want = bandGainDb ((float) f, c.lo, c.hi, (Slope) slope, gain, phase);
                        const double e = std::abs (responseDb (h, f, fs) - want) / std::abs (gain);
                        (f > 10000.0 ? badHigh : bad) = std::max (f > 10000.0 ? badHigh : bad, e);
                        if (std::abs (gain) < 4.0f)
                            check (std::abs (want / gain - bandWeight ((float) f, c.lo, c.hi, (Slope) slope)) < 0.06, "the weight is the shape for small gains");
                    }
                    worst = std::max (worst, bad);
                    worstHigh = std::max (worstHigh, badHigh);
                    check (bad < tolerance && badHigh < toleranceHigh, juce::String (name (phase, quality)) + " " + num (c.lo, 0) + "-" + num (c.hi, 0) + " slope " + juce::String (slope) + " gain " + num (gain, 0)
                           + ": off by " + num (100 * bad) + " % below 10 kHz, " + num (100 * badHigh) + " % above");
                }
        std::cout << "  " << name (phase, quality) << " " << num (fs, 0) << ": worst " << num (100 * worst) << " % of the gain below 10 kHz, " << num (100 * worstHigh) << " % above" << std::endl;
    }
}

static test::Suite shapeZero ("dsp shape zero latency", [] { compareResponse (Phase::zeroLatency, 0, 48000.0, 0.03f, 0.12f); });
static test::Suite shapeZeroOs ("dsp shape zero latency 2x", [] { compareResponse (Phase::zeroLatency, 1, 48000.0, 0.01f, 0.03f); });
static test::Suite shapeLinear ("dsp shape linear", [] { compareResponse (Phase::linear, 0, 48000.0, 0.02f, 0.02f); });

static test::Suite joined ("dsp joined bands flat", []
{
    for (auto p : { Phase::zeroLatency, Phase::linear })
        for (int slope = 0; slope < 3; ++slope)
            for (float gain : { -18.0f, 6.0f })
            {
                Rig r;
                const float edges[] = { 20, 55, 110, 700, 800, 3000, 9000, 14000, 20000 };
                for (int b = 0; b < 8; ++b) r.band (b, edges[b], edges[b + 1]).gainDb = gain;
                r.s.slope = slope;
                r.prepare (p, 0);
                const auto h = r.impulse (r.latency() + 16000);
                double worst = 0;
                for (double f = 22; f < 23000; f *= 1.07) worst = std::max (worst, std::abs (responseDb (h, f, 48000.0) - gain));
                check (worst < 0.01, juce::String (name (p)) + " slope " + juce::String (slope) + ": " + num (worst, 4) + " dB off flat");
            }
    // overlapping bands add up in dB where both are fully on, in both modes
    for (auto p : { Phase::zeroLatency, Phase::linear })
    {
        Rig r;
        r.band (0, 100, 4000).gainDb = -12.0f;
        r.band (1, 400, 10000).gainDb = -12.0f;
        r.prepare (p, 0);
        const double d = responseDb (r.impulse (r.latency() + 16000), 1200.0, 48000.0);
        check (std::abs (d + 24.0) < 0.3, juce::String (name (p)) + ": two overlapping bands of -12 dB give " + num (d) + " dB");
    }
});
