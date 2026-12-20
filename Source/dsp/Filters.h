#pragma once
#include "Engine.h"
#include "Vec2.h"

/*  The filters of the Zero Latency path, all trapezoidal state-variable sections: their state stays meaningful while the
    coefficients move, so gains and edges can be modulated quickly without instability. */

namespace stmb
{

/** Coefficients of one second-order section in mix form: y = m0 x + m1 band + m2 low. */
struct SectionCoeffs { Vec2 a1, a2, a3, m0, m1, m2; };

struct SectionState
{
    Vec2 s1 = Vec2::all (0.0), s2 = Vec2::all (0.0);

    inline Vec2 tick (const SectionCoeffs& c, Vec2 x) noexcept
    {
        const Vec2 v3 = x - s2;
        const Vec2 v1 = c.a1 * s1 + c.a2 * v3;
        const Vec2 v2 = s2 + c.a2 * s1 + c.a3 * v3;
        s1 = v1 + v1 - s1;
        s2 = v2 + v2 - s2;
        return c.m0 * x + c.m1 * v1 + c.m2 * v2;
    }
};

/** Damping (1 / Q) of section i of a Butterworth filter of even order. */
inline double butterworthDamping (int order, int i) noexcept { return 2.0 * std::cos (juce::MathConstants<double>::pi * (2 * i + 1) / (2.0 * order)); }

//==============================================================================
/** One band's equaliser: a Butterworth-style high shelf of +G dB at the low edge and one of -G dB at the high edge, in
    series (an open side has no filter). At 0 dB it is exactly transparent; two bands with the same gain and a shared edge
    cancel there exactly, because the shelf of -G is the exact inverse of the shelf of +G.

    Poles and zeros are mapped with z = exp (s T), not with the bilinear transform: near Nyquist the bilinear shape is up to
    3 dB off (of a gain of 12) for an edge at 16 kHz / 48 kHz, this one 0 to 1 dB. */
class BandShelves
{
public:
    struct Key
    {
        int order = 0;                              // 2, 4, 8
        bool lowOpen = false, highOpen = false;
        int channels = (int) Channels::stereo;
        bool operator== (const Key& o) const noexcept { return order == o.order && lowOpen == o.lowOpen && highOpen == o.highOpen && channels == o.channels; }
    };

    void start (const Key& k) noexcept
    {
        key = k;
        half = k.order / 2;
        numSections = (k.lowOpen && k.highOpen) ? 0 : (k.lowOpen || k.highOpen) ? half : k.order;
        for (int i = 0; i < half; ++i)
        {
            damping[i] = 0.5 * butterworthDamping (k.order, i);
            rotation[i] = std::sqrt (1.0 - damping[i] * damping[i]);
        }
        for (auto& s : state) s = SectionState {};
        hasCoeffs = false;
    }
    const Key& getKey() const noexcept { return key; }

    /** Filters n samples of L/R (or M/S) pairs, gliding linearly to the design for these gains (dB, per lane) and edges
        (rad/sample). `moving` = false: nothing changed since the last call. */
    void process (Vec2* x, int n, Vec2 gainDb, double lowW, double highW, bool moving) noexcept
    {
        if (moving || ! hasCoeffs)
        {
            design (gainDb, lowW, highW);
            if (! hasCoeffs) { current = target; broad = broadTarget; hasCoeffs = true; }
            else { glide (x, n); return; }
        }
        if (numSections == 0) { for (int i = 0; i < n; ++i) x[i] = x[i] * broad; return; }
        for (int i = 0; i < n; ++i)
        {
            Vec2 y = x[i];
            for (int s = 0; s < numSections; ++s) y = state[(size_t) s].tick (current[(size_t) s], y);
            x[i] = y;
        }
    }

private:
    Key key;
    int half = 0, numSections = 0;
    double damping[4] {}, rotation[4] {};
    std::array<SectionState, 8> state;
    std::array<SectionCoeffs, 8> current, target;
    Vec2 broad = Vec2::all (1.0), broadTarget = Vec2::all (1.0);
    bool hasCoeffs = false;

    void glide (Vec2* x, int n) noexcept
    {
        const Vec2 f = Vec2::all (1.0 / n);
        if (numSections == 0)
        {
            const Vec2 d = (broadTarget - broad) * f;
            for (int i = 0; i < n; ++i) { broad += d; x[i] = x[i] * broad; }
            broad = broadTarget;
            return;
        }
        std::array<SectionCoeffs, 8> step;
        for (int s = 0; s < numSections; ++s)
        {
            auto& c = current[(size_t) s]; auto& t = target[(size_t) s]; auto& d = step[(size_t) s];
            d.a1 = (t.a1 - c.a1) * f;  d.a2 = (t.a2 - c.a2) * f;  d.a3 = (t.a3 - c.a3) * f;
            d.m0 = (t.m0 - c.m0) * f;  d.m1 = (t.m1 - c.m1) * f;  d.m2 = (t.m2 - c.m2) * f;
        }
        for (int i = 0; i < n; ++i)
        {
            Vec2 y = x[i];
            for (int s = 0; s < numSections; ++s)
            {
                auto& c = current[(size_t) s]; const auto& d = step[(size_t) s];
                c.a1 += d.a1; c.a2 += d.a2; c.a3 += d.a3; c.m0 += d.m0; c.m1 += d.m1; c.m2 += d.m2;
                y = state[(size_t) s].tick (c, y);
            }
            x[i] = y;
        }
        current = target;
    }

    /** A conjugate pair at radius w (rad/sample) and the given damping, as the section's squared and damped frequency. */
    struct Pair { Vec2 g2, gk; };
    static Pair place (Vec2 w, double damp, double rot) noexcept
    {
        const Vec2 h = (0.5 * damp) * w, u = least (rot * w, juce::MathConstants<double>::pi) * Vec2::all (0.5);
        const Vec2 h2 = h * h, u2 = u * u;
        const Vec2 sh = h * (1.0 + h2 * (1.0 / 6 + h2 * (1.0 / 120 + h2 * (1.0 / 5040 + h2 * (1.0 / 362880 + h2 * (1.0 / 39916800 + h2 * (1.0 / 6227020800.0 + h2 * Vec2::all (1.0 / 1307674368000.0))))))));
        const Vec2 sn = u * (1.0 + u2 * (-1.0 / 6 + u2 * (1.0 / 120 + u2 * (-1.0 / 5040 + u2 * (1.0 / 362880 + u2 * (-1.0 / 39916800 + u2 * Vec2::all (1.0 / 6227020800.0)))))));
        const Vec2 sh2 = sh * sh, sn2 = sn * sn;
        const Vec2 d = Vec2::all (1.0) / (sh2 + 1.0 - sn2);
        return { (sh2 + sn2) * d, 2.0 * sh * root (1.0 + sh2) * d };
    }

    /** One section with its poles at `poles`, zeros at `zeros` and the gain `dc` at 0 Hz. */
    static void makeSection (SectionCoeffs& c, Vec2 poles, Vec2 zeros, double damp, double rot, Vec2 dc) noexcept
    {
        const Pair p = place (poles, damp, rot), z = place (zeros, damp, rot);
        const Vec2 top = dc * p.g2 / z.g2, g = root (p.g2);
        c.a1 = Vec2::all (1.0) / (1.0 + p.gk + p.g2);
        c.a2 = g * c.a1;
        c.a3 = p.g2 * c.a1;
        c.m0 = top;
        c.m1 = top * (z.gk - p.gk) / g;
        c.m2 = dc - top;
    }

    void design (Vec2 gainDb, double lowW, double highW) noexcept
    {
        constexpr double toLog = 0.11512925464970228;   // ln (10) / 20
        if (numSections == 0) { broadTarget = Vec2::make (std::exp (gainDb[0] * toLog), std::exp (gainDb[1] * toLog)); return; }
        const double k = toLog / (2.0 * key.order);
        const double r0 = std::exp (gainDb[0] * k), r1 = juce::exactlyEqual (gainDb[0], gainDb[1]) ? r0 : std::exp (gainDb[1] * k);
        const Vec2 rho = Vec2::make (r0, r1), inv = Vec2::all (1.0) / rho, one = Vec2::all (1.0);
        int s = 0;
        if (! key.lowOpen)       // high shelf, +G above the low edge
            for (int i = 0; i < half; ++i) makeSection (target[(size_t) s++], lowW * rho, lowW * inv, damping[i], rotation[i], one);
        if (! key.highOpen)
        {
            if (key.lowOpen)     // low shelf, +G below the high edge
            {
                const Vec2 r2 = rho * rho, dc = r2 * r2;
                for (int i = 0; i < half; ++i) makeSection (target[(size_t) s++], highW * inv, highW * rho, damping[i], rotation[i], dc);
            }
            else                 // high shelf, -G above the high edge
                for (int i = 0; i < half; ++i) makeSection (target[(size_t) s++], highW * inv, highW * rho, damping[i], rotation[i], one);
        }
    }
};

//==============================================================================
/** The ranges that can be heard: [low, high] pairs, sorted, not touching; 0 = open below, 1e9 = open above. */
struct Ranges
{
    static constexpr int kMax = kMaxBands + 1;
    int count = 0;
    std::array<double, kMax> low {}, high {};

    /** The soloed ranges (or everything) without the muted ones. `everything`: nothing is taken away. */
    static Ranges audible (const EngineSettings&, bool& everything) noexcept;
};

/** Lets only `Ranges` through: one band pass (low cut and high cut, each -6 dB at its edge, with the chosen slope) per
    range, summed. Edges glide; a different set of ranges needs a new instance and a cross-fade. */
class RangeFilter
{
public:
    void start (const Ranges& r, int slopeOrderToUse, double sampleRate) noexcept
    {
        order = slopeOrderToUse;
        fs = sampleRate;
        sections = order / 2;
        // two Butterworth filters of half the order in series: -6 dB at the edge, the slope the menu says
        if (order == 2) damping[0] = 2.0;
        else for (int i = 0; i < sections; ++i) damping[i] = butterworthDamping (order / 2, i % (order / 4));
        ranges = wanted = r;
        for (auto& s : state) s = SectionState {};
        design();
    }
    bool sameShape (const Ranges& r, int slopeOrderToUse) const noexcept
    {
        if (r.count != ranges.count || slopeOrderToUse != order) return false;
        for (int i = 0; i < r.count; ++i)
            if ((r.low[(size_t) i] <= 0.0) != (ranges.low[(size_t) i] <= 0.0) || (r.high[(size_t) i] > 1.0e8) != (ranges.high[(size_t) i] > 1.0e8)) return false;
        return true;
    }
    void setTarget (const Ranges& r) noexcept { wanted = r; }

    /** Adds the audible part of x, times a gain that runs from g0 to g1, to y. */
    void process (const Vec2* x, Vec2* y, int n, float g0, float g1, double glideAmount) noexcept
    {
        bool moved = false;
        for (int i = 0; i < ranges.count; ++i)
        {
            moved = approach (ranges.low[(size_t) i], wanted.low[(size_t) i], glideAmount) || moved;
            moved = approach (ranges.high[(size_t) i], wanted.high[(size_t) i], glideAmount) || moved;
        }
        if (moved) design();
        const double dg = (double) (g1 - g0) / n;
        for (int r = 0; r < ranges.count; ++r)
        {
            auto* lowCut = &state[(size_t) (r * 8)];
            auto* highCut = lowCut + 4;
            const bool hasLow = ranges.low[(size_t) r] > 0.0, hasHigh = ranges.high[(size_t) r] < 1.0e8;
            const auto* cl = &coeffs[(size_t) (r * 8)];
            const auto* ch = cl + 4;
            double g = g0;
            for (int i = 0; i < n; ++i)
            {
                Vec2 v = x[i];
                if (hasLow)  for (int s = 0; s < sections; ++s) v = lowCut[s].tick (cl[s], v);
                if (hasHigh) for (int s = 0; s < sections; ++s) v = highCut[s].tick (ch[s], v);
                g += dg;
                y[i] += g * v;
            }
        }
    }

    /** Moves a frequency towards its target (in octaves); false once it is there. Double: the steps of one-sample blocks
        are too small for a float. */
    static bool approach (double& v, double target, double amount) noexcept
    {
        if (juce::exactlyEqual (v, target)) return false;
        if (v <= 0.0 || std::abs (v - target) < 1.0e-5 * target) v = target;
        else v *= std::pow (target / v, amount);
        return true;
    }

private:
    int order = 4, sections = 2;
    double fs = 48000.0, damping[4] {};
    Ranges ranges, wanted;
    std::array<SectionState, Ranges::kMax * 8> state;
    std::array<SectionCoeffs, Ranges::kMax * 8> coeffs;

    void design() noexcept
    {
        for (int r = 0; r < ranges.count; ++r)
            for (int side = 0; side < 2; ++side)
            {
                const double hz = side == 0 ? ranges.low[(size_t) r] : ranges.high[(size_t) r];
                if (hz <= 0.0 || hz > 1.0e8) continue;
                for (int s = 0; s < sections; ++s) coeffs[(size_t) (r * 8 + side * 4 + s)] = cut (side == 0, hz, fs, damping[s]);
            }
    }

public:
    static SectionCoeffs cut (bool lowCut, double hz, double sampleRate, double k) noexcept
    {
        const double g = std::tan (juce::MathConstants<double>::pi * juce::jmin (hz, 0.49 * sampleRate) / sampleRate);
        const double a1 = 1.0 / (1.0 + g * (g + k));
        return { Vec2::all (a1), Vec2::all (g * a1), Vec2::all (g * g * a1), Vec2::all (lowCut ? 1.0 : 0.0), Vec2::all (lowCut ? -k : 0.0), Vec2::all (lowCut ? -1.0 : 1.0) };
    }
};

} // namespace stmb
