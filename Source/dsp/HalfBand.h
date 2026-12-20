#pragma once
#include <juce_dsp/juce_dsp.h>

namespace stmb
{

/** Stereo 2x up and down sampler (linear-phase half-band FIR, `Side` taps on each side of the centre that are not zero).
    Up followed by down delays by exactly 2 * Side - 1 samples of the low rate: always a whole number, so the changed signal
    can be added to an untouched, delayed input without any phase error. */
template <int Side>
class HalfBand
{
public:
    static constexpr int roundTrip = 2 * Side - 1;      // samples at the low rate

    HalfBand()
    {
        // Kaiser window, about 100 dB
        constexpr int centre = 2 * Side - 1;
        const double beta = 10.0, norm = bessel (beta);
        double sum = 0.0;
        for (int i = 0; i < Side; ++i)
        {
            const int k = 2 * i + 1;
            const double x = (double) k / (centre + 1);
            const double v = std::sin (juce::MathConstants<double>::halfPi * k) / (juce::MathConstants<double>::pi * k) * bessel (beta * std::sqrt (1.0 - x * x)) / norm;
            taps[i] = (float) v;
            sum += v;
        }
        for (auto& t : taps) t = (float) (t * 0.25 / sum);    // both sides together 0.5, like the centre: exactly 1 at 0 Hz
        reset();
    }
    void reset() noexcept { for (auto& h : upHistory) h.fill (0.0f); for (auto& h : evenHistory) h.fill (0.0f); for (auto& h : oddHistory) h.fill (0.0f); }

    /** n low-rate samples -> 2 n. */
    void up (int channel, const float* in, float* out, int n) noexcept
    {
        auto& h = upHistory[(size_t) channel];
        float* x = work;                                        // [2 Side - 1 old samples][n new]
        std::copy (h.begin(), h.end(), x);
        std::copy (in, in + n, x + kOld);
        symmetric (x, fir, n, 2.0f);
        for (int i = 0; i < n; ++i) { out[2 * i] = fir[i]; out[2 * i + 1] = x[Side + i]; }
        std::copy (x + n, x + n + kOld, h.begin());
    }

    /** 2 n samples -> n low-rate samples. */
    void down (int channel, const float* in, float* out, int n) noexcept
    {
        auto& he = evenHistory[(size_t) channel];
        auto& ho = oddHistory[(size_t) channel];
        float* x = work;
        std::copy (he.begin(), he.end(), x);
        for (int i = 0; i < n; ++i) x[kOld + i] = in[2 * i];
        symmetric (x, fir, n, 1.0f);
        std::copy (x + n, x + n + kOld, he.begin());
        // the centre tap sits on the odd samples
        std::copy (ho.begin(), ho.end(), x);
        for (int i = 0; i < n; ++i) x[Side + i] = in[2 * i + 1];
        for (int i = 0; i < n; ++i) out[i] = fir[i] + 0.5f * x[i];
        std::copy (x + n, x + n + Side, ho.begin());
    }

    static constexpr int kMaxLow = 128;

private:
    static constexpr int kOld = 2 * Side - 1;
    float taps[Side] {};
    std::array<std::array<float, (size_t) kOld>, 2> upHistory {}, evenHistory {};
    std::array<std::array<float, (size_t) Side>, 2> oddHistory {};
    float work[kOld + kMaxLow] {}, fir[kMaxLow] {};

    /** y[i] = scale * sum over k of taps[k] * (the two samples at equal distance around the centre between two samples) */
    void symmetric (const float* x, float* y, int n, float scale) const noexcept
    {
        std::fill (y, y + n, 0.0f);
        for (int k = 0; k < Side; ++k)
        {
            const float t = taps[k] * scale;
            const float* a = x + Side - 1 - k;
            const float* b = x + Side + k;
            for (int i = 0; i < n; ++i) y[i] += t * (a[i] + b[i]);
        }
    }
    static double bessel (double x) noexcept
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k) { term *= (x * 0.5 / k) * (x * 0.5 / k); sum += term; }
        return sum;
    }
};

} // namespace stmb
