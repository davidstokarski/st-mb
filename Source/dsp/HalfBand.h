#pragma once
#include <st_shell/st_shell.h>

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
        using namespace st::dsp;
        float t[Side];
        for (int k = 0; k < Side; ++k) t[k] = taps[k] * scale;
        x += Side - 1;
        int i = 0;
        for (; i + 16 <= n; i += 16)
        {
            Float4 p = four (0.0f), q = p, r = p, s = p;
            const float* a = x + i;
            const float* b = x + i + 1;
            for (int k = 0; k < Side; ++k, --a, ++b)
            {
                const Float4 c = four (t[k]);
                p += c * (load4 (a) + load4 (b));          q += c * (load4 (a + 4) + load4 (b + 4));
                r += c * (load4 (a + 8) + load4 (b + 8));  s += c * (load4 (a + 12) + load4 (b + 12));
            }
            store4 (y + i, p); store4 (y + i + 4, q); store4 (y + i + 8, r); store4 (y + i + 12, s);
        }
        for (; i < n; ++i)
        {
            float sum = 0.0f;
            for (int k = 0; k < Side; ++k) sum += t[k] * (x[i - k] + x[i + 1 + k]);
            y[i] = sum;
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
