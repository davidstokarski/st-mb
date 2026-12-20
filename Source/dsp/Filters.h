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
    Vec2 s1 = pair (0.0), s2 = pair (0.0);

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
/** Low and high cuts in series (the sections RangeFilter::cut makes) while their coefficients stand still: the same filters
    in the direct form, which needs less than half the work. The trapezoidal state stays the one that counts; load() takes
    it over and store() gives it back, so a change of coefficients goes on exactly as if the filters had always run in that
    form. */
class SteadyCuts
{
public:
    static constexpr int kMax = 8;

    /** The first `n` of `which` name the sections in the order they follow each other. */
    void load (const SectionCoeffs* coeffs, const SectionState* states, const int* which, int n) noexcept
    {
        count = n;
        total = 1.0;
        for (int i = 0; i < n; ++i)
        {
            const auto& c = coeffs[which[i]];
            const auto& s = states[which[i]];
            auto& m = maps[i];
            const double a1 = c.a1[0], a2 = c.a2[0], a3 = c.a3[0], m1 = c.m1[0], m2 = c.m2[0];
            const bool low = c.m0[0] > 0.5;                                   // a low cut: numerator 1 -2 1, else 1 2 1
            first[i] = low ? -2.0 : 2.0;
            p1[i] = 2.0 * (a3 - a1);
            p2[i] = (2.0 * a1 - 1.0) * (1.0 - 2.0 * a3) + 4.0 * a2 * a2;
            total *= low ? a1 : a3;                                           // the sections run at unity; the gain comes last
            // the direct form's state: what comes out in the next two samples if nothing goes in
            const double c1 = m1 * a1 + m2 * a2, c2 = m2 * (1.0 - a3) - m1 * a2;
            m.a = c1;                                       m.b = c2;
            m.c = c1 * (2.0 * a3 - 1.0) + c2 * 2.0 * a2;    m.d = c2 * (1.0 - 2.0 * a1) - c1 * 2.0 * a2;
            m.scale = total;
            const double k = 1.0 / total;
            z1[i] = k * (m.a * s.s1 + m.b * s.s2);
            z2[i] = k * (m.c * s.s1 + m.d * s.s2);
        }
    }
    void store (SectionState* states, const int* which) const noexcept
    {
        for (int i = 0; i < count; ++i)
        {
            const auto& m = maps[i];
            const double k = m.scale / (m.a * m.d - m.b * m.c);
            states[which[i]].s1 = k * (m.d * z1[i] - m.b * z2[i]);
            states[which[i]].s2 = k * (m.a * z2[i] - m.c * z1[i]);
        }
    }
    /** Calls use (i, y) with every filtered sample; multiply it by getGain(). */
    template <typename Use> void run (const Vec2* x, int n, Use&& use) noexcept
    {
        switch (count)
        {
            case 0: for (int i = 0; i < n; ++i) use (i, x[i]); break;
            case 1: runSections<1> (x, n, use); break;
            case 2: runSections<2> (x, n, use); break;
            case 3: runSections<3> (x, n, use); break;
            case 4: runSections<4> (x, n, use); break;
            case 5: runSections<5> (x, n, use); break;
            case 6: runSections<6> (x, n, use); break;
            case 7: runSections<7> (x, n, use); break;
            default: runSections<8> (x, n, use); break;
        }
    }
    double getGain() const noexcept { return total; }

private:
    struct Map { double a = 1.0, b = 0.0, c = 0.0, d = 1.0, scale = 1.0; };
    int count = 0;
    double total = 1.0, first[kMax] {}, p1[kMax] {}, p2[kMax] {};
    Map maps[kMax];
    Vec2 z1[kMax], z2[kMax];

    template <int sections, typename Use> void runSections (const Vec2* x, int n, Use&& use) noexcept
    {
        Vec2 b[sections], a1[sections], a2[sections], s1[sections], s2[sections];
        for (int s = 0; s < sections; ++s) { b[s] = pair (first[s]); a1[s] = pair (p1[s]); a2[s] = pair (p2[s]); s1[s] = z1[s]; s2[s] = z2[s]; }
        for (int i = 0; i < n; ++i)
        {
            Vec2 v = x[i];
            for (int s = 0; s < sections; ++s)
            {
                const Vec2 y = v + s1[s];
                s1[s] = s2[s] + b[s] * v - a1[s] * y;
                s2[s] = v - a2[s] * y;
                v = y;
            }
            use (i, v);
        }
        for (int s = 0; s < sections; ++s) { z1[s] = s1[s]; z2[s] = s2[s]; }
    }
};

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
        const bool linked = juce::exactlyEqual (gainDb[0], gainDb[1]);
        if (moving || ! hasCoeffs)
        {
            if (linked) designLinked (gainDb[0], lowW, highW); else design (gainDb, lowW, highW);
            if (! hasCoeffs) { current = target; broad = broadTarget; hasCoeffs = true; same = linked; }
            else
            {
                if (linked && same && numSections > 0) glideLinked (x, n); else glide (x, n);
                same = linked;
                return;
            }
        }
        if (numSections == 0) { for (int i = 0; i < n; ++i) x[i] = x[i] * broad; return; }
        auto* s = state.data();
        const auto* c = current.data();
        if (numSections == 1) { hold<1> (x, n, s, c); return; }
        if (numSections == 2) { hold<2> (x, n, s, c); return; }
        for (int i = 0; i < numSections; i += 4) hold<4> (x, n, s + i, c + i);
    }

private:
    Key key;
    int half = 0, numSections = 0;
    double damping[4] {}, rotation[4] {};
    std::array<SectionState, 8> state;
    std::array<SectionCoeffs, 8> current, target;
    Vec2 broad = pair (1.0), broadTarget = pair (1.0);
    bool hasCoeffs = false, same = false;                       // same: both lanes have the same coefficients

    /** Nothing moves. */
    template <int sections> static void hold (Vec2* x, int n, SectionState* states, const SectionCoeffs* coeffs) noexcept
    {
        SectionState s[sections];
        SectionCoeffs c[sections];
        for (int i = 0; i < sections; ++i) { s[i] = states[i]; c[i] = coeffs[i]; }
        for (int i = 0; i < n; ++i)
        {
            Vec2 y = x[i];
            for (int k = 0; k < sections; ++k) y = s[k].tick (c[k], y);
            x[i] = y;
        }
        for (int i = 0; i < sections; ++i) states[i] = s[i];
    }

    void glide (Vec2* x, int n) noexcept
    {
        const Vec2 f = pair (1.0 / n);
        if (numSections == 0)
        {
            const Vec2 d = (broadTarget - broad) * f;
            for (int i = 0; i < n; ++i) { broad += d; x[i] = x[i] * broad; }
            broad = broadTarget;
            return;
        }
        int s = 0;
        for (; s + 2 <= numSections; s += 2) glideSections<2> (x, n, f, &state[(size_t) s], &current[(size_t) s], &target[(size_t) s]);
        if (s < numSections) glideSections<1> (x, n, f, &state[(size_t) s], &current[(size_t) s], &target[(size_t) s]);
        current = target;
    }
    template <int sections> static void glideSections (Vec2* x, int n, Vec2 f, SectionState* states, const SectionCoeffs* from, const SectionCoeffs* to) noexcept
    {
        SectionState s[sections];
        SectionCoeffs c[sections], d[sections];
        for (int i = 0; i < sections; ++i)
        {
            s[i] = states[i]; c[i] = from[i];
            d[i].a1 = (to[i].a1 - c[i].a1) * f;  d[i].a2 = (to[i].a2 - c[i].a2) * f;  d[i].a3 = (to[i].a3 - c[i].a3) * f;
            d[i].m0 = (to[i].m0 - c[i].m0) * f;  d[i].m1 = (to[i].m1 - c[i].m1) * f;  d[i].m2 = (to[i].m2 - c[i].m2) * f;
        }
        for (int i = 0; i < n; ++i)
        {
            Vec2 y = x[i];
            for (int k = 0; k < sections; ++k)
            {
                c[k].a1 += d[k].a1; c[k].a2 += d[k].a2; c[k].a3 += d[k].a3; c[k].m0 += d[k].m0; c[k].m1 += d[k].m1; c[k].m2 += d[k].m2;
                y = s[k].tick (c[k], y);
            }
            x[i] = y;
        }
        for (int i = 0; i < sections; ++i) states[i] = s[i];
    }

    void glideLinked (Vec2* x, int n) noexcept
    {
        auto* s = state.data();
        const auto* c = current.data();
        const auto* t = target.data();
        if (numSections == 1)      glideTogether<1> (x, n, s, c, t);
        else if (numSections == 2) glideTogether<2> (x, n, s, c, t);
        else for (int i = 0; i < numSections; i += 4) glideTogether<4> (x, n, s + i, c + i, t + i);
        current = target;
    }
    /** The same for both lanes: then two coefficients share a vector and half as many have to be moved along. */
    template <int sections> static void glideTogether (Vec2* x, int n, SectionState* states, const SectionCoeffs* from, const SectionCoeffs* to) noexcept
    {
        const Vec2 f = pair (1.0 / n);
        Vec2 s1[sections], s2[sections], a[sections], b[sections], m[sections], da[sections], db[sections], dm[sections];
        for (int k = 0; k < sections; ++k)
        {
            const auto& c = from[k];
            const auto& t = to[k];
            s1[k] = states[k].s1;                         s2[k] = states[k].s2;
            a[k] = pair (c.a1[0], c.a2[0]);         da[k] = (pair (t.a1[0], t.a2[0]) - a[k]) * f;
            b[k] = pair (c.a3[0], c.m0[0]);         db[k] = (pair (t.a3[0], t.m0[0]) - b[k]) * f;
            m[k] = pair (c.m1[0], c.m2[0]);         dm[k] = (pair (t.m1[0], t.m2[0]) - m[k]) * f;
        }
        for (int i = 0; i < n; ++i)
        {
            Vec2 y = x[i];
            for (int k = 0; k < sections; ++k)
            {
                a[k] += da[k]; b[k] += db[k]; m[k] += dm[k];
                const Vec2 v3 = y - s2[k];
                const Vec2 v1 = firstOf (a[k]) * s1[k] + secondOf (a[k]) * v3;
                const Vec2 v2 = s2[k] + secondOf (a[k]) * s1[k] + firstOf (b[k]) * v3;
                s1[k] = v1 + v1 - s1[k];
                s2[k] = v2 + v2 - s2[k];
                y = secondOf (b[k]) * y + firstOf (m[k]) * v1 + secondOf (m[k]) * v2;
            }
            x[i] = y;
        }
        for (int k = 0; k < sections; ++k) { states[k].s1 = s1[k]; states[k].s2 = s2[k]; }
    }

    /** A conjugate pair at radius w (rad/sample) and the given damping, as the section's squared and damped frequency. */
    struct Pair { Vec2 g2, gk; };
    static Pair place (Vec2 w, double damp, double rot) noexcept
    {
        const Vec2 h = (0.5 * damp) * w, u = least (rot * w, juce::MathConstants<double>::pi) * pair (0.5);
        const Vec2 h2 = h * h, u2 = u * u;
        const Vec2 sh = h * (1.0 + h2 * (1.0 / 6 + h2 * (1.0 / 120 + h2 * (1.0 / 5040 + h2 * (1.0 / 362880 + h2 * (1.0 / 39916800 + h2 * (1.0 / 6227020800.0 + h2 * pair (1.0 / 1307674368000.0))))))));
        const Vec2 sn = u * (1.0 + u2 * (-1.0 / 6 + u2 * (1.0 / 120 + u2 * (-1.0 / 5040 + u2 * (1.0 / 362880 + u2 * (-1.0 / 39916800 + u2 * pair (1.0 / 6227020800.0)))))));
        const Vec2 sh2 = sh * sh, sn2 = sn * sn;
        const Vec2 d = pair (1.0) / (sh2 + 1.0 - sn2);
        return { (sh2 + sn2) * d, 2.0 * sh * root (1.0 + sh2) * d };
    }

    /** One section with its poles at `poles`, zeros at `zeros` and the gain `dc` at 0 Hz. */
    static void makeSection (SectionCoeffs& c, Vec2 poles, Vec2 zeros, double damp, double rot, Vec2 dc) noexcept
    {
        const Pair p = place (poles, damp, rot), z = place (zeros, damp, rot);
        const Vec2 top = dc * p.g2 / z.g2, g = root (p.g2);
        c.a1 = pair (1.0) / (1.0 + p.gk + p.g2);
        c.a2 = g * c.a1;
        c.a3 = p.g2 * c.a1;
        c.m0 = top;
        c.m1 = top * (z.gk - p.gk) / g;
        c.m2 = dc - top;
    }

    /** design() with the same gain in both lanes: the poles and the zeros of a section are placed side by side instead. */
    void designLinked (double gainDb, double lowW, double highW) noexcept
    {
        constexpr double toLog = 0.11512925464970228;   // ln (10) / 20
        if (numSections == 0) { broadTarget = pair (std::exp (gainDb * toLog)); return; }
        const double rho = std::exp (gainDb * (toLog / (2.0 * key.order))), inv = 1.0 / rho;
        int s = 0;
        const auto add = [&] (double poles, double zeros, double dc)
        {
            for (int i = 0; i < half; ++i)
            {
                const Pair both = place (pair (poles, zeros), damping[i], rotation[i]);
                const double g2 = both.g2[0], gk = both.gk[0], top = dc * g2 / both.g2[1], g = std::sqrt (g2), a1 = 1.0 / (1.0 + gk + g2);
                auto& c = target[(size_t) s++];
                c.a1 = pair (a1);   c.a2 = pair (g * a1);                          c.a3 = pair (g2 * a1);
                c.m0 = pair (top);  c.m1 = pair (top * (both.gk[1] - gk) / g);     c.m2 = pair (dc - top);
            }
        };
        if (! key.lowOpen) add (lowW * rho, lowW * inv, 1.0);
        if (! key.highOpen) { const double r2 = rho * rho; add (highW * inv, highW * rho, key.lowOpen ? r2 * r2 : 1.0); }
    }

    void design (Vec2 gainDb, double lowW, double highW) noexcept
    {
        constexpr double toLog = 0.11512925464970228;   // ln (10) / 20
        if (numSections == 0) { broadTarget = pair (std::exp (gainDb[0] * toLog), std::exp (gainDb[1] * toLog)); return; }
        const double k = toLog / (2.0 * key.order);
        const double r0 = std::exp (gainDb[0] * k), r1 = juce::exactlyEqual (gainDb[0], gainDb[1]) ? r0 : std::exp (gainDb[1] * k);
        const Vec2 rho = pair (r0, r1), inv = pair (1.0) / rho, one = pair (1.0);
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
        loaded = false;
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
            auto& c = cuts[(size_t) r];
            const double all = c.getGain();
            double g = g0;
            c.run (x, n, [&] (int i, Vec2 v) { g += dg; y[i] += (g * all) * v; });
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
    std::array<SteadyCuts, Ranges::kMax> cuts;      // these run; `state` is only up to date while the coefficients change
    bool loaded = false;

    /** The sections of a range that are in use, in their order. */
    int sectionsOf (int r, int (&which)[8]) const noexcept
    {
        int n = 0;
        if (ranges.low[(size_t) r] > 0.0)    for (int s = 0; s < sections; ++s) which[n++] = s;
        if (ranges.high[(size_t) r] < 1.0e8) for (int s = 0; s < sections; ++s) which[n++] = 4 + s;
        return n;
    }

    void design() noexcept
    {
        int which[8];
        if (loaded)
            for (int r = 0; r < ranges.count; ++r) { sectionsOf (r, which); cuts[(size_t) r].store (&state[(size_t) (r * 8)], which); }
        place();
        for (int r = 0; r < ranges.count; ++r)
        {
            const int n = sectionsOf (r, which);
            cuts[(size_t) r].load (&coeffs[(size_t) (r * 8)], &state[(size_t) (r * 8)], which, n);
        }
        loaded = true;
    }
    void place() noexcept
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
        return { pair (a1), pair (g * a1), pair (g * g * a1), pair (lowCut ? 1.0 : 0.0), pair (lowCut ? -k : 0.0), pair (lowCut ? -1.0 : 1.0) };
    }
};

} // namespace stmb
