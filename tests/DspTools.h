#pragma once
#include "Harness.h"
#include <random>

/** Helpers for the engine tests: a rig around stmb::Engine, test signals and measurements. */
namespace dsp
{
using namespace stmb;
using Signal = std::vector<float>;
struct Pair { Signal l, r; size_t size() const { return l.size(); } };

inline double toDb (double g) { return 20.0 * std::log10 (std::max (1.0e-12, std::abs (g))); }
inline juce::String num (double v, int d = 2) { return juce::String (v, d); }

inline Signal sine (double hz, double fs, int n, double amp = 1.0, double phase = 0.3)
{
    Signal s ((size_t) n);
    for (int i = 0; i < n; ++i) s[(size_t) i] = (float) (amp * std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / fs + phase));
    return s;
}
inline Signal noise (int n, double amp, unsigned seed)
{
    std::mt19937 g (seed);
    std::uniform_real_distribution<float> d ((float) -amp, (float) amp);
    Signal s ((size_t) n);
    for (auto& v : s) v = d (g);
    return s;
}
inline Pair both (const Signal& s) { return { s, s }; }
inline double rms (const Signal& s, int from, int to) { double t = 0; for (int i = from; i < to; ++i) t += (double) s[(size_t) i] * s[(size_t) i]; return std::sqrt (t / std::max (1, to - from)); }

/** dB of a and b's difference (b read `delay` later), relative to a's level. */
inline double nullDb (const Signal& a, const Signal& b, int delay, int from = 0)
{
    double d = 0, e = 1.0e-30;
    for (int i = from; i + delay < (int) b.size(); ++i) { const double v = (double) b[(size_t) (i + delay)] - a[(size_t) i]; d += v * v; e += (double) a[(size_t) i] * a[(size_t) i]; }
    return 10.0 * std::log10 (d / e + 1.0e-30);
}

/** Level of one frequency in an impulse response. */
inline double responseDb (const Signal& h, double hz, double fs)
{
    double re = 0, im = 0, c = 1, s = 0;
    const double w = 2.0 * juce::MathConstants<double>::pi * hz / fs, cw = std::cos (w), sw = std::sin (w);
    for (size_t i = 0; i < h.size(); ++i)
    {
        re += h[i] * c; im += h[i] * s;
        const double t = c * cw - s * sw; s = s * cw + c * sw; c = t;
        if ((i & 1023) == 1023) { c = std::cos (w * (double) (i + 1)); s = std::sin (w * (double) (i + 1)); }
    }
    return toDb (std::sqrt (re * re + im * im));
}

struct Rig
{
    Engine engine;
    EngineSettings s;
    double fs;
    int channels, block = 64;

    explicit Rig (double rate = 48000.0, int ch = 2) : fs (rate), channels (ch) { engine.setOffline (true); }

    /** Call after changing `s` for the first time: prepares with those settings. */
    void prepare (Phase p = Phase::zeroLatency, int quality = 0)
    {
        engine.setSettings (s);
        engine.setConfiguration (p, quality);
        engine.prepare (fs, block, channels);
    }
    BandSettings& band (int i, float lo, float hi)
    {
        auto& b = s.bands[(size_t) i];
        b.used = true; b.lowHz = lo; b.highHz = hi; b.scLowHz = lo; b.scHighHz = hi; b.rangeDb = 0.0f;   // gain only until a test says more
        return b;
    }
    /** Runs the engine over a whole signal; `each` is called before every block with its first sample. */
    Pair run (const Pair& in, const std::function<void (int)>& each = {}, const Pair* side = nullptr)
    {
        Pair out = in;
        const int n = (int) in.size();
        for (int at = 0; at < n; at += block)
        {
            if (each) each (at);
            const int k = std::min (block, n - at);
            float* p[2] = { out.l.data() + at, out.r.data() + at };
            juce::AudioBuffer<float> b (p, channels, k), sc;
            if (side != nullptr)
            {
                float* q[2] = { const_cast<float*> (side->l.data()) + at, const_cast<float*> (side->r.data()) + at };
                sc.setDataToReferTo (q, side->r.empty() ? 1 : 2, k);
            }
            engine.setSettings (s);
            engine.process (b, side != nullptr ? &sc : nullptr, k);
        }
        return out;
    }
    /** Impulse response, its time 0 = the moment the impulse goes in. (It goes in late: the gains of the bands reach the audio
        one latency after the start, and linear phase rings before the impulse.) */
    Signal impulse (int length)
    {
        const int wait = latency() + 256;
        Signal x ((size_t) (wait + length), 0.0f);
        x[(size_t) wait] = 1.0f;
        auto y = run (both (x)).l;
        y.erase (y.begin(), y.begin() + wait);
        return y;
    }
    int latency() const { return engine.getLatencySamples(); }
    float meter (int b) const { return engine.meters[(size_t) b].gainChangeDb.load(); }
};

inline const char* name (Phase p) { return p == Phase::linear ? "linear" : "zero"; }
inline juce::String name (Phase p, int q) { return juce::String (name (p)) + (q == 0 ? " off" : q == 1 ? " 2x" : " 4x"); }
}
