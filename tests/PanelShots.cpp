#include "Harness.h"
#include <st_shell/testing/st_gestures.h>

// Pictures of the panel, the footer and their states.
using namespace stmb;

namespace
{
    /** Eight bands side by side, one per colour. */
    void eightBands (StMbProcessor& p, int selected)
    {
        const float edges[] = { 30, 70, 160, 350, 800, 1800, 4000, 9000, 18000 };
        for (int b = 0; b < kMaxBands; ++b)
        {
            test::setBand (p, b, "used", 1);
            test::setBand (p, b, "low", edges[b]);
            test::setBand (p, b, "high", edges[b + 1]);
            test::setBand (p, b, "threshold", -40.0f + 4.0f * (float) b);
            test::setBand (p, b, "gain", (float) b - 4.0f);
        }
        p.uiState.setProperty ("selectedBand", selected, nullptr);
    }
    void selected (StMbProcessor& p, std::initializer_list<std::pair<const char*, float>> values)
    {
        test::designState (p);
        for (auto& [suffix, v] : values) test::setBand (p, 1, suffix, v);
    }

    std::vector<std::unique_ptr<test::Shot>> shots;
    struct Register
    {
        Register()
        {
            auto add = [] (const juce::String& name, std::function<void (StMbProcessor&)> setup, std::function<void (StMbEditor&)> after = {}, float scale = 1.0f)
            {
                static std::vector<juce::String> names;   // the harness keeps a copy, but takes a C string
                names.push_back (name);
                shots.push_back (std::make_unique<test::Shot> (names.back().toRawUTF8(), std::move (setup), std::move (after), scale, 40));
            };
            for (int b = 0; b < kMaxBands; ++b)
                add ("panel_colour_" + juce::String (b + 1), [b] (StMbProcessor& p) { eightBands (p, b); });
            for (int m = 0; m < 4; ++m)
                add ("panel_mode_" + juce::String (m + 1), [m] (StMbProcessor& p) { selected (p, { { "mode", (float) m } }); });
            add ("panel_none", [] (StMbProcessor& p) { test::designState (p); p.uiState.setProperty ("selectedBand", -1, nullptr); });
            add ("panel_hover", test::designState, [] (StMbEditor& e)
            {
                for (auto* s : { "ratio", "release" })
                {
                    auto* k = e.getPanel().getKnob (s);
                    k->mouseEnter (st::testing::mouseEvent (*k, k->getLocalBounds().getCentre().toFloat()));
                }
            });
            add ("panel_all_on", [] (StMbProcessor& p)
            {
                selected (p, { { "auto_release", 1 }, { "solo", 1 }, { "mute", 1 }, { "sc_source", 1 }, { "chan", 1 }, { "mode", 2 }, { "gain", 0 },
                               { "ratio", 100 }, { "range", 0 } });
            });
            add ("panel_sidechain", [] (StMbProcessor& p) { selected (p, { { "sc_source", 3 }, { "chan", 2 } }); });
            add ("panel_left", [] (StMbProcessor& p) { selected (p, { { "sc_source", 2 }, { "chan", 3 } }); });
            add ("panel_band_off", [] (StMbProcessor& p) { selected (p, { { "bypass", 1 } }); });
            add ("panel_bypass", [] (StMbProcessor& p)
            {
                test::designState (p);
                test::set (p, ids::bypass, 1);
                test::set (p, ids::quality, 2);
                test::set (p, ids::phase, 1);
                test::set (p, ids::inputGain, -12.5f);
                test::set (p, ids::outputGain, 10.5f);
            });
            add ("panel_typing", test::designState, [] (StMbEditor& e)
            {
                e.getPanel().getKnob ("gain")->showTextEntry();
                e.getPanel().getKnob ("threshold")->showTextEntry();
            });
            // halfway: from one band to the next, and on the way out
            add ("panel_between", test::designState, [] (StMbEditor& e)
            {
                e.driveFramesManually();
                e.selectBand (2);
                for (int i = 0; i < 4; ++i) e.stepFrame (1.0 / 60.0);
            });
            add ("panel_leaving", test::designState, [] (StMbEditor& e)
            {
                e.driveFramesManually();
                e.selectBand (-1);
                for (int i = 0; i < 4; ++i) e.stepFrame (1.0 / 60.0);
            });
            add ("panel_delta", [] (StMbProcessor& p) { selected (p, { { "release", 5 }, { "release_fast", 0.8f } }); test::set (p, ids::delta, 1); test::set (p, ids::outputGain, -12.5f); }, [] (StMbEditor& e)
            {
                auto* k = e.getPanel().getKnob ("release");
                k->mouseEnter (st::testing::mouseEvent (*k, k->getLocalBounds().getCentre().toFloat()));
            });
            add ("panel_delta_small", [] (StMbProcessor& p) { test::designState (p); test::set (p, ids::delta, 1); test::set (p, ids::bypass, 1); test::set (p, ids::inputGain, -12.5f); }, {}, 0.75f);
            add ("panel_small", test::designState, {}, 0.75f);
        }
    } registerShots;
}
