#include "DspTools.h"
using namespace dsp;
using test::check;

// What moving gains do to the rest of the sound: neighbours outside the band, and images above half the sample rate.

static test::Suite leak ("dsp moving gain stays in the band", []
{
    // a gated 500 Hz tone works the band 200..1200 hard; a steady tone far outside must stay steady
    const double fs = 48000.0;
    const int n = 96000;
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (double outside : { 40.0, 8000.0 })
            for (float attack : { 0.05f, 5.0f })
            {
                Rig r (fs);
                auto& b = r.band (0, 200, 1200);
                b.rangeDb = 24; b.ratio = 100; b.kneeDb = 0; b.thresholdDb = -40; b.attackMs = attack; b.releaseMs = 40;
                r.prepare (phase);
                auto gate = sine (500, fs, n, 0.5);
                for (int i = 0; i < n; ++i) { const double t = std::fmod (i / fs, 0.25); gate[(size_t) i] *= (float) juce::jlimit (0.0, 1.0, std::min (t / 0.005, (0.12 - t) / 0.005)); }
                const auto steady = sine (outside, fs, n, 0.1);
                Signal x = gate;
                for (size_t i = 0; i < x.size(); ++i) x[i] += steady[i];
                const auto a = r.run (both (x)).l;
                // the same movement without the steady tone: the difference is what became of the tone
                Rig q (fs);
                q.s = r.s;
                q.s.bands[0].source = (int) Source::sidechain;
                q.prepare (phase);
                const auto key = both (x), plain = both (gate);
                const auto c = q.run (plain, {}, &key).l;
                Signal tone (x.size());
                for (size_t i = 0; i < x.size(); ++i) tone[i] = a[i] - c[i];
                // its level over time (the phase does turn a little in zero latency: every filter without latency does that)
                const int window = outside < 100 ? 1200 : 240;
                double most = -100, least = 100;
                for (int at = 12000; at + window < n; at += 120)
                {
                    Signal w (tone.begin() + at, tone.begin() + at + window);
                    const double l = responseDb (w, outside, fs) - toDb (0.05 * window);
                    most = std::max (most, l);
                    least = std::min (least, l);
                }
                const double still = bandGainDb ((float) outside, 200, 1200, Slope::db24, r.meter (0) - 24.0f, phase);
                std::cout << "  " << name (phase) << ", " << outside << " Hz, attack " << attack << " ms: level moves " << num (least, 3) << " .. " << num (most, 3)
                          << " dB (the band's skirt at -24 dB: " << num (still, 3) << ")" << std::endl;
                const double room = outside < 100 ? 0.6 : 0.05;       // below 200 Hz a quick change shows as a short bend of the note's phase
                check (least > still - room && most < room, "a tone outside the band keeps its level");
            }
});

static test::Suite images ("dsp oversampling", []
{
    // A 19013 Hz tone whose gain jumps 50 times a second as quickly as it can. Honest sidebands sit at 13 Hz + a multiple of
    // 50 Hz; what is folded back from above half the sample rate lands at 37 Hz + a multiple of 50 Hz.
    const double fs = 48000.0;
    const int n = 48000;
    double level[2][3];
    for (auto phase : { Phase::zeroLatency, Phase::linear })
        for (int q = 0; q < 3; ++q)
        {
            Rig r (fs);
            auto& b = r.band (0, 8000, 20000);
            b.rangeDb = 24; b.ratio = 100; b.kneeDb = 0; b.thresholdDb = -30; b.attackMs = 0.05f; b.releaseMs = 5; b.source = (int) Source::sidechain;
            r.prepare (phase, q);
            auto key = sine (15000, fs, n, 1.0);
            for (int i = 0; i < n; ++i) if ((i / 480) % 2) key[(size_t) i] = 0.0f;
            const auto k = both (key);
            const auto y = r.run (both (sine (19013, fs, n, 0.5)), {}, &k).l;
            Signal tail (y.begin() + 7680 , y.begin() + 7680 + 38400);
            for (size_t i = 0; i < tail.size(); ++i) tail[i] *= (float) (1.0 - std::cos (2.0 * juce::MathConstants<double>::pi * (double) i / (double) tail.size()));
            double sum = 0;
            for (double f = 1037; f < 16000; f += 50) sum += std::pow (10.0, responseDb (tail, f, fs) / 10.0);
            level[(int) phase][q] = 10.0 * std::log10 (sum) - 20.0 * std::log10 ((double) tail.size());
        }
    for (int p = 0; p < 2; ++p)
    {
        std::cout << "  " << name ((Phase) p) << ": off " << num (level[p][0], 1) << ", 2x " << num (level[p][1], 1) << ", 4x " << num (level[p][2], 1) << " dB" << std::endl;
        check (level[p][1] < level[p][0] - 6.0 && level[p][2] < level[p][1] - 0.5, "more oversampling, less folded back");
    }
});
