#pragma once
#include "Harness.h"
#include <st_shell/testing/st_gestures.h>

// The sound of the approved drawing, as levels along x (a port of the drawing's own spectrum), for pictures that can be
// compared with it, and for measuring the same scene every time.
namespace test::displaystill
{
struct Random
{
    int32_t s;
    double next()
    {
        s = (int32_t) ((uint32_t) s + 0x6D2B79F5u);
        auto shifted = [] (uint32_t v, int n) { return v >> n; };
        uint32_t t = ((uint32_t) s ^ shifted ((uint32_t) s, 15)) * (1u | (uint32_t) s);
        t = (t + (t ^ shifted (t, 7)) * (61u | t)) ^ t;
        return (double) (t ^ shifted (t, 14)) / 4294967296.0;
    }
};

/** dB at t = 0..1 across the display. */
inline double level (double t)
{
    struct Wave { double f, p, a; };
    static const std::vector<Wave> waves = []
    {
        Random r { 5 };
        std::vector<Wave> w;
        for (int i = 0; i < 46; ++i)
        {
            const double f = 4 + i * 2.7 + r.next() * 3, p = r.next() * 6.28, a = (.5 + r.next() * .6) / (1 + i * .07);
            w.push_back ({ f, p, a });
        }
        return w;
    }();
    static constexpr double peaks[][3] = { { .145, .016, .30 }, { .235, .012, .36 }, { .30, .010, .20 }, { .345, .009, .22 }, { .40, .013, .15 }, { .455, .010, .17 },
                                           { .52, .018, .12 }, { .585, .011, .16 }, { .645, .022, .10 }, { .72, .02, .13 }, { .80, .03, .07 } };
    double v = .40 - .02 * std::cos (t * 5) - .16 * std::max (0.0, t - .45) - .75 * std::max (0.0, .12 - t) * 3.2 - 2.6 * std::max (0.0, t - .955) * 3;
    for (auto& p : peaks) v += p[2] * std::exp (-std::pow ((t - p[0]) / p[1], 2.0));
    double s = 0;
    for (auto& w : waves) s += w.a * std::sin (t * w.f * 2.4 + w.p);
    return std::max (-65.5, -70 + 60 * juce::jlimit (0.004, 1.0, v + s * .0125 * (.6 + t)));
}

/** The drawing's levels; the output is lowered by the bands' gain changes. edgePx: the drawing's own edges (7.2) instead of
    the filters' shape. */
inline std::unique_ptr<stmb::BandDisplay::Still> make (StMbEditor& e, std::array<float, 8> change, float edgePx = 0.0f)
{
    auto& p = dynamic_cast<StMbProcessor&> (*e.getAudioProcessor());
    auto s = std::make_unique<stmb::BandDisplay::Still>();
    for (size_t x = 0; x < s->preDb.size(); ++x)
    {
        const double at = (double) x / 982.4;
        s->preDb[x] = (float) level (juce::jlimit (0.0, 1.0, at));
        double sum = 0;
        for (int b = 0; b < 8; ++b)
        {
            if (! p.isBandUsed (b)) continue;
            const auto b1 = p.getBandSettings (b);
            const double lo = stmb::BandDisplay::xForHz (b1.lowHz), hi = stmb::BandDisplay::xForHz (b1.highHz);
            sum += change[(size_t) b] / ((1 + std::exp ((lo - (double) x) / 5.6)) * (1 + std::exp (((double) x - hi) / 5.6)));
        }
        s->postDb[x] = s->preDb[x] + (float) sum;
    }
    s->gainChangeDb = change;
    s->outDb = { -8.0f, -9.5f };
    s->outHoldDb = -4.1f;
    s->edgePx = edgePx;
    return s;
}
}
