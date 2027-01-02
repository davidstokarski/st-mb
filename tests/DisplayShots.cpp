// Pictures of the display. The design shot shows the drawing's own sound and gain changes, so it can be laid over the drawing.
#include "Harness.h"
#include "DisplayStill.h"

using namespace test;

namespace
{
    auto still (std::array<float, 8> change = { -3.4f, -5.6f, -7.2f, -2.4f }, float edgePx = 0.0f)
    {
        return [change, edgePx] (StMbEditor& e)
        {
            auto& d = e.getDisplay();
            d.showStill (displaystill::make (e, change, edgePx));
        };
    }

    void addBand (StMbProcessor& p, int b, float lo, float hi, float gain = 0.0f, float range = 10.0f)
    {
        setBand (p, b, "used", 1);
        setBand (p, b, "low", lo);
        setBand (p, b, "high", hi);
        setBand (p, b, "gain", gain);
        setBand (p, b, "range", range);
    }
    void choose (StMbProcessor& p, int b) { p.uiState.setProperty ("selectedBand", b, nullptr); }

    void eight (StMbProcessor& p)
    {
        const float edges[] = { 20, 60, 130, 300, 800, 1800, 4200, 9000, 20000 };
        for (int b = 0; b < 8; ++b) addBand (p, b, edges[b], edges[b + 1], (float) ((b * 5) % 7) - 3.0f, 6.0f + (float) b);
        choose (p, 3);
    }

    Shot design  ("d01_design", designState, still ({ -3.4f, -5.6f, -7.2f, -2.4f }, 7.2f));      // with the drawing's edges
    Shot real    ("d00_design_real", designState, still());
    Shot live    ("d02_live", designState);
    Shot nothing ("d03_empty", {}, still ({}));
    Shot all8    ("d04_eight", eight, still ({ -3, -5, -2, -7, -4, -1.5f, -6, -2.5f }));
    Shot full    ("d05_full_range", [] (StMbProcessor& p) { addBand (p, 0, 20, 20000, 2.0f, 8.0f); choose (p, 0); }, still ({ -4.2f }));
    Shot none    ("d06_none_selected", [] (StMbProcessor& p) { designState (p); choose (p, -1); }, still());
    Shot joined  ("d07_joined", [] (StMbProcessor& p)
    {
        addBand (p, 0, 60, 250, 3.0f);
        addBand (p, 1, 250, 1500, -4.0f);
        addBand (p, 2, 1500, 7000, 1.0f);
        choose (p, 1);
    }, still ({ -4, -6, -3 }));
    Shot up      ("d08_up", [] (StMbProcessor& p)
    {
        designState (p);
        setBand (p, 1, "mode", (float) stmb::Mode::compressUp);
        setBand (p, 2, "mode", (float) stmb::Mode::expandUp);
        setBand (p, 3, "mode", (float) stmb::Mode::expand);
    }, still ({ -3.4f, 5.6f, 4.0f, -2.4f }));
    Shot listen  ("d09_listen", [] (StMbProcessor& p)
    {
        designState (p);
        setBand (p, 1, "sc_source", (float) stmb::Source::custom);
        setBand (p, 1, "sc_low", 2000);
        setBand (p, 1, "sc_high", 7000);
    }, still());
    Shot off     ("d10_mute_bypass", [] (StMbProcessor& p) { designState (p); setBand (p, 0, "bypass", 1); setBand (p, 2, "mute", 1); }, still ({ 0, -5.6f, -7.2f, -2.4f }));
    Shot solo    ("d11_solo", [] (StMbProcessor& p) { designState (p); setBand (p, 1, "solo", 1); }, still());
    Shot scaled  ("d12_scale75", designState, still(), 0.75f);
    Shot narrow  ("d13_narrow", [] (StMbProcessor& p)
    {
        addBand (p, 0, 20, 26, 4.0f);
        addBand (p, 1, 400, 448, 2.0f);
        addBand (p, 2, 448, 502, -3.0f);
        addBand (p, 3, 502, 563, 5.0f);
        addBand (p, 4, 900, 1200, 0.0f);
        addBand (p, 5, 15000, 20000, -2.0f);
        choose (p, 1);
    }, still ({ -4, -5, -6, -3, -7, -5 }));
    Shot extreme ("d14_extreme", [] (StMbProcessor& p)
    {
        addBand (p, 0, 40, 200, 24.0f, 36.0f);
        addBand (p, 1, 400, 2000, -24.0f, 36.0f);
        addBand (p, 2, 4000, 12000, 12.0f, 36.0f);
        setBand (p, 2, "mode", (float) stmb::Mode::compressUp);
        choose (p, 0);
    }, still ({ -20, -12, 20 }));
    Shot hovered ("d15_gap", designState, [] (StMbEditor& e)
    {
        still() (e);
        auto& d = e.getDisplay();
        const auto where = juce::Point<float> (stmb::BandDisplay::xForHz (150.0f), 150.0f);
        d.mouseMove (st::testing::mouseEvent (d, where, 0));
    });
}

#include <st_shell/testing/st_gestures.h>

namespace
{
    /** The pointer rests on, or drags, something. */
    auto pointing (std::function<void (stmb::BandDisplay&)> what)
    {
        return [what] (StMbEditor& e) { still() (e); what (e.getDisplay()); };
    }
    Shot hoverEdge ("d16_hover_edge", designState, pointing ([] (auto& d) { d.mouseMove (st::testing::mouseEvent (d, { stmb::BandDisplay::xForHz (1200.0f), 300.0f })); }));
    Shot hoverPlus ("d17_hover_plus", designState, pointing ([] (auto& d)
    {
        const juce::Point<float> at (stmb::BandDisplay::xForHz (1800.0f), d.getLineY (stmb::BandDisplay::xForHz (1800.0f)));
        d.mouseMove (st::testing::mouseEvent (d, at));
        for (int i = 0; i < 60; ++i) d.tick (1.0 / 60.0);
        d.mouseMove (st::testing::mouseEvent (d, d.getPlusBounds().getCentre()));
    }));
    Shot dragPill ("d18_drag_pill", designState, pointing ([] (auto& d)
    {
        const auto at = d.getPillBounds (2).getCentre();
        d.mouseDown (st::testing::mouseEvent (d, at));
        for (float y = 0.0f; y > -50.0f; y -= 2.0f) d.mouseDrag (st::testing::mouseEvent (d, at.translated (0.0f, y)));
    }));
    Shot typePill ("d20_type_pill", designState, pointing ([] (auto& d) { st::testing::doubleClick (d, d.getPillBounds (1).getCentre()); }));
    Shot typeEdge ("d21_type_edge", designState, pointing ([] (auto& d)
    {
        const juce::Point<float> at (stmb::BandDisplay::xForHz (6000.0f), 300.0f);
        d.mouseMove (st::testing::mouseEvent (d, at));
        st::testing::doubleClick (d, at);
    }));
    Shot typeEnd ("d22_type_first_edge", [] (StMbProcessor& p) { designState (p); setBand (p, 0, "low", 22.0f); }, pointing ([] (auto& d) { st::testing::doubleClick (d, { stmb::BandDisplay::xForHz (22.0f), 300.0f }); }));
    Shot typeListen ("d23_type_listening", [] (StMbProcessor& p)
    {
        designState (p);
        setBand (p, 1, "sc_source", 1);
        setBand (p, 1, "sc_low", 500);
        setBand (p, 1, "sc_high", 2000);
    }, pointing ([] (auto& d) { st::testing::doubleClick (d, { d.getListenBounds().getRight(), d.getListenBounds().getCentreY() }); }));
    Shot hoverJoint ("d19_hover_joint", designState, pointing ([] (auto& d) { d.mouseMove (st::testing::mouseEvent (d, d.getJointBounds (2).getCentre())); }));
}
