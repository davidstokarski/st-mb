#include "Harness.h"
#include <st_shell/testing/st_gestures.h>

// The control panel, the footer and the editor's selection logic. The display is only used through its interface.
using namespace stmb;
using test::check;

namespace
{
    struct Window
    {
        StMbProcessor p;
        std::unique_ptr<juce::AudioProcessorEditor> ed;
        explicit Window (bool design = true, float scale = 1.0f)
        {
            p.setPlayConfigDetails (2, 2, 48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            if (design) test::designState (p);
            p.apvts.copyState();            // values reach the tree now, not in the first undo step
            p.undoManager.clearUndoHistory();
            open (scale);
        }
        ~Window() { ed.reset(); }
        void open (float scale = 1.0f)
        {
            ed.reset (p.createEditor());
            ed->setSize (juce::roundToInt (StMbEditor::designWidth * scale), juce::roundToInt (StMbEditor::designHeight * scale));
            e().driveFramesManually();
        }
        StMbEditor& e() { return dynamic_cast<StMbEditor&> (*ed); }
        BandPanel& panel() { return e().getPanel(); }
        void run (double seconds) { for (double t = 0.0; t < seconds; t += 1.0 / 60.0) e().stepFrame (1.0 / 60.0); }
        float value (const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }
        int ui() { return (int) p.uiState.getProperty ("selectedBand", -1); }
        /** The selection is the same everywhere. */
        bool selected (int b) { return e().getDisplay().getSelectedBand() == b && ui() == b && (b < 0 ? ! panel().isOpen() : panel().isOpen() && panel().getBand() == b); }
    };

    const juce::StringArray panelSuffixes { "threshold", "bypass", "auto_release", "solo", "mute", "mode", "chan", "sc_source",
                                            "range", "ratio", "knee", "link", "attack", "release", "lookahead", "gain" };

    void drag (juce::Component& c, juce::Point<float> from, float dy, int steps = 12)
    {
        c.mouseDown (st::testing::mouseEvent (c, from));
        for (int i = 1; i <= steps; ++i) c.mouseDrag (st::testing::mouseEvent (c, from.translated (0.0f, dy * (float) i / (float) steps)));
        c.mouseUp (st::testing::mouseEvent (c, from.translated (0.0f, dy)));
    }
    juce::Point<float> middle (juce::Component& c)
    {
        if (auto* k = dynamic_cast<st::Knob*> (&c)) return k->getDialBounds().getCentre();
        return c.getLocalBounds().toFloat().getCentre();
    }
    juce::StringArray items (const juce::PopupMenu& m)
    {
        juce::StringArray r;
        for (juce::PopupMenu::MenuItemIterator it (m); it.next();) if (! it.getItem().isSeparator) r.add (it.getItem().text);
        return r;
    }
    /** A text field's async clean-up reaches for the message loop. */
    void settle() { st::pumpMessages (0.03); }
}

static test::Suite binding ("panel binding", []
{
    Window w;
    for (int b = 0; b < 4; ++b)
    {
        w.e().selectBand (b);
        check (w.selected (b), "band " + juce::String (b + 1) + " is selected everywhere");
        for (auto& s : panelSuffixes)
        {
            auto* c = w.panel().getControl (s);
            check (c != nullptr && c->getParameter().getParameterID() == ids::band (b, s), "band " + juce::String (b + 1) + ": control for " + s);
        }
        // moving a control moves this band and no other
        std::vector<float> others;
        for (int o = 0; o < kMaxBands; ++o) others.push_back (w.value (ids::band (o, "ratio")));
        drag (*w.panel().getKnob ("ratio"), middle (*w.panel().getKnob ("ratio")), -40.0f);
        for (int o = 0; o < kMaxBands; ++o)
            check ((std::abs (w.value (ids::band (o, "ratio")) - others[(size_t) o]) > 0.1f) == (o == b), "ratio of band " + juce::String (o + 1) + " with band " + juce::String (b + 1) + " selected");
        for (auto* s : { "solo", "mute", "auto_release", "bypass" })
        {
            auto* c = w.panel().getControl (s);
            const float before = w.value (ids::band (b, s));
            st::testing::click (*c, middle (*c));
            check (! juce::exactlyEqual (w.value (ids::band (b, s)), before), juce::String (s) + " switches");
            st::testing::click (*c, middle (*c));
        }
    }
    // the controls reach the end of their glide, and show the parameter
    w.run (1.0);
    for (auto* s : { "threshold", "range", "gain" })
        check (juce::exactlyEqual (w.panel().getKnob (s)->getShown(), w.p.param (ids::band (3, s)).getValue()), juce::String (s) + " shows the parameter after the glide");
    check (w.panel().getColour() == bandColour (3), "the panel ends in the band's colour");
});

static test::Suite glide ("panel glide", []
{
    Window w;
    w.run (0.5);
    auto shown = [&w] { return w.panel().getKnob ("threshold")->getShown(); };
    const float before = shown();
    const auto colour = w.panel().getColour();
    test::setBand (w.p, 3, "threshold", -55.0f);
    w.e().selectBand (3);
    check (std::abs (shown() - before) < 0.001f, "another band's dial starts where the last one stood");
    float last = shown(), biggest = 0.0f;
    for (int i = 0; i < 60; ++i) { w.e().stepFrame (1.0 / 60.0); biggest = juce::jmax (biggest, std::abs (shown() - last)); last = shown(); }
    check (biggest < 0.3f * std::abs (w.p.param (ids::band (3, "threshold")).getValue() - before) + 0.001f, "no frame jumps more than a third of the way");
    check (w.panel().getColour() != colour, "the colour has changed");

    // closing and opening
    w.e().selectBand (-1);
    check (w.panel().isVisible() && w.panel().getOpenness() > 0.99f, "closing starts from the open panel");
    w.e().stepFrame (1.0 / 60.0);
    check (w.panel().getOpenness() > 0.5f && w.panel().getOpenness() < 1.0f, "it fades");
    w.run (1.0);
    check (! w.panel().isVisible() && w.panel().getSlide() > 0, "closed: gone");
    w.e().selectBand (1);
    check (w.panel().isVisible() && w.panel().getOpenness() < 0.01f, "opening starts from nothing");
    w.run (1.0);
    check (w.panel().getOpenness() >= 1.0f && w.panel().getSlide() == 0 && w.panel().getBounds() == BandPanel::getWindowBounds(), "open: in its place");

    // a wheel step glides, a drag is direct
    auto* k = w.panel().getKnob ("knee");
    drag (*k, middle (*k), -30.0f);
    check (juce::exactlyEqual (k->getShown(), k->getParameter().getValue()) || std::abs (k->getShown() - k->getParameter().getValue()) < 0.001f, "the arc follows a drag directly");
});

static test::Suite selection ("panel selection", []
{
    Window w;
    check (w.selected (1), "the window opens with the stored band");
    check (w.panel().getOpenness() >= 1.0f, "and shows its panel at once");

    w.panel().getCloseButton().onClick();
    check (w.selected (-1), "the close button deselects");
    w.run (0.5);
    w.e().getDisplay().onSelectionChanged (2);
    check (w.selected (2), "a selection in the display opens the panel");
    check (w.e().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)), "Esc is used");
    check (w.selected (-1), "Esc deselects");
    w.run (0.5);
    check (! w.e().keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)), "Esc without a panel is left to the host");
    w.e().selectBand (6);
    check (w.selected (-1), "a band that is not used cannot be selected");

    // removed and added bands
    w.e().selectBand (2);
    test::setBand (w.p, 2, "used", 0);
    w.run (0.1);
    check (w.selected (-1), "a removed band deselects");
    test::setBand (w.p, 5, "used", 1);
    w.run (0.1);
    check (w.selected (5), "a new band is selected");
    test::setBand (w.p, 0, "used", 0);
    w.run (0.1);
    check (w.selected (5), "removing another band keeps the selection");

    // undo of a removal brings the band and its panel back
    w.p.apvts.copyState();
    w.p.undoManager.beginNewTransaction();
    test::setBand (w.p, 5, "used", 0);
    w.p.apvts.copyState();
    w.run (0.1);
    check (w.selected (-1), "removed");
    w.p.undoManager.undo();
    w.run (0.1);
    check (w.selected (5), "undo brings the band and the panel back");

    // a preset without bands, and a restored session
    juce::MemoryBlock state;
    w.p.getStateInformation (state);
    w.p.presets.loadDefault();
    w.run (0.1);
    check (w.selected (-1), "the Init preset has no band and no panel");
    w.p.setStateInformation (state.getData(), (int) state.getSize());
    w.run (0.1);
    check (w.selected (5), "a restored session brings its selection");
    settle();

    // typing a gain at its pill selects the band, and its knob follows
    auto& d = w.e().getDisplay();
    st::testing::doubleClick (d, d.getPillBounds (3).getCentre());
    check (w.selected (3), "typing a gain selects the band");
    auto* field = st::testing::openField (d);
    check (field != nullptr, "and opens a text field");
    if (field != nullptr)
    {
        field->setText ("-4.5", false);
        field->onReturnKey();
        check (std::abs (w.value (ids::band (3, "gain")) + 4.5f) < 0.01f && w.panel().getKnob ("gain")->getValueText().startsWith ("-4.5"), "the typed gain is set: " + w.panel().getKnob ("gain")->getValueText());
    }
    settle();
});

static test::Suite gestures ("panel gestures", []
{
    Window w;
    auto report = [] (bool ok, const juce::String& what) { check (ok, what); };
    check (st::testing::checkGestures (w.panel(), report) == 9, "nine knobs on the panel");
    check (st::testing::checkGestures (w.e().getFooter(), report) == 3, "three number boxes in the footer");
    settle();

    // fine drag
    auto* k = w.panel().getKnob ("threshold");
    auto travel = [&] (int mods)
    {
        k->getParameter().setValueNotifyingHost (0.5f);
        const auto from = middle (*k);
        k->mouseDown (st::testing::mouseEvent (*k, from));
        k->mouseDrag (st::testing::mouseEvent (*k, from.translated (0.0f, -60.0f), 1, mods));
        k->mouseUp (st::testing::mouseEvent (*k, from.translated (0.0f, -60.0f), 1, mods));
        return k->getParameter().getValue() - 0.5f;
    };
    const float coarse = travel (0), fine = travel (juce::ModifierKeys::shiftModifier);
    check (std::abs (coarse - 0.1f) < 0.001f && std::abs (fine - 0.02f) < 0.001f, "60 px are 6 of 60 dB, a fifth of it with Shift");

    // the caption turns into the value, also on the dial the hit area is the disc
    auto* dial = w.panel().getDial();
    check (dial->hitTest (ThresholdDial::size / 2, 100) && ! dial->hitTest (4, 4), "the dial takes the mouse on its disc only");

    // typed texts
    for (auto [suffix, text, value] : { std::tuple { "ratio", "inf", 100.0f }, { "ratio", "2.5:1", 2.5f }, { "threshold", "-18", -18.0f },
                                        { "release", "1.2 s", 1200.0f }, { "attack", "3", 3.0f }, { "link", "40%", 40.0f } })
    {
        auto* knob = w.panel().getKnob (suffix);
        knob->showTextEntry();
        auto* field = st::testing::openField (*knob);
        check (field != nullptr, juce::String (suffix) + ": text field");
        if (field == nullptr) continue;
        field->setText (text, false);
        field->onReturnKey();
        check (std::abs (w.value (ids::band (1, suffix)) - value) < 0.02f * juce::jmax (1.0f, std::abs (value)), juce::String (suffix) + ": typed " + text);
        settle();
    }
});

static test::Suite fastRelease ("panel release below 5 ms", []
{
    Window w;
    auto* k = w.panel().getKnob ("release");
    const auto main = ids::band (1, "release"), low = ids::band (1, "release_fast");
    w.p.param (main).setValueNotifyingHost (w.p.param (main).convertTo0to1 (12.0f));
    w.p.apvts.copyState();
    w.p.undoManager.clearUndoHistory();
    drag (*k, middle (*k), 480.0f, 60);
    w.run (1.0);
    check (std::abs (w.p.getBandSettings (1).releaseMs - 0.1f) < 0.001f && k->getShown() < 0.001f, "the knob goes down to 0.1 ms (" + juce::String (w.p.getBandSettings (1).releaseMs, 2) + "), and its arc with it");
    w.p.apvts.copyState();
    w.p.undoManager.undo();
    check (std::abs (w.value (main) - 12.0f) < 0.05f && std::abs (w.value (low) - 5.0f) < 0.001f && ! w.p.undoManager.canUndo(), "one undo step");
    for (auto& [text, ms] : { std::pair { "0.4 ms", 0.4f }, { "60 ms", 60.0f }, { "2", 2.0f }, { "5", 5.0f } })
    {
        k->showTextEntry();
        auto* field = st::testing::openField (*k);
        check (field != nullptr, "text field");
        if (field == nullptr) break;
        field->setText (text, false);
        field->onReturnKey();
        check (std::abs (w.p.getBandSettings (1).releaseMs - ms) < 0.02f, juce::String ("typed ") + text + " is " + juce::String (w.p.getBandSettings (1).releaseMs, 2) + " ms");
        settle();
    }

    // the card in the multiview has the same
    auto strip = w.p.createStripView();
    strip->setSize (760, st::CardView::openHeight);
    auto& card = dynamic_cast<st::CardView&> (*strip);
    card.tick (1.0 / 60.0);
    bool there = false;
    for (int i = 0; auto* c = card.getKnob (i); ++i)
        if (c->getParameter().getParameterID().endsWith ("release"))
        {
            drag (*c, middle (*c), 480.0f, 60);
            const int b = c->getParameter().getParameterID().substring (1, 2).getIntValue() - 1;
            there = std::abs (w.p.getBandSettings (b).releaseMs - 0.1f) < 0.001f;
        }
    check (there, "the card's Release goes down to 0.1 ms too");
});

static test::Suite undo ("panel undo", []
{
    Window w;
    auto& um = w.p.undoManager;
    for (auto* suffix : { "threshold", "range", "ratio", "knee", "link", "attack", "release", "lookahead", "gain" })
    {
        auto* k = w.panel().getKnob (suffix);
        const auto id = ids::band (1, suffix);
        const float before = w.value (id);
        const float dy = k->getParameter().getValue() > 0.6f ? 60.0f : -60.0f;
        w.p.apvts.copyState();
        um.beginNewTransaction();
        // values reach the undo history while the drag goes on
        const auto from = middle (*k);
        k->mouseDown (st::testing::mouseEvent (*k, from));
        for (int i = 1; i <= 6; ++i)
        {
            k->mouseDrag (st::testing::mouseEvent (*k, from.translated (0.0f, dy * (float) i / 6.0f)));
            w.p.apvts.copyState();
        }
        k->mouseUp (st::testing::mouseEvent (*k, from.translated (0.0f, dy)));
        w.p.apvts.copyState();
        const float after = w.value (id);
        check (std::abs (after - before) > 1.0e-3f, juce::String (suffix) + ": dragged");
        um.undo();
        check (std::abs (w.value (id) - before) < 0.02f, juce::String (suffix) + ": one undo takes the whole drag back");
        um.redo();
        check (std::abs (w.value (id) - after) < 0.02f, juce::String (suffix) + ": redo");
        um.undo();
    }
    w.run (1.0);
    check (std::abs (w.panel().getKnob ("threshold")->getShown() - w.p.param (ids::band (1, "threshold")).getValue()) < 1.0e-4f, "the dial follows undo");
});

static test::Suite live ("panel live dial", []
{
    Window w;
    auto* dial = w.panel().getDial();
    auto meter = [&w] (float db) { w.p.getEngine().meters[1].gainChangeDb.store (db); w.e().stepFrame (1.0 / 60.0); };
    auto hold = [&] (float db)
    {
        // the meter as the engine would leave it, with audio that counts as running
        const std::vector<float> silence (64, 0.0f);
        const float* ch[] = { silence.data(), silence.data() };
        for (int i = 0; i < 60; ++i) { w.p.postAnalyzer.push (ch, 2, 64); meter (db); }
    };
    hold (-5.6f);
    check (dial->getLiveText() == "GR 5.6", "compressing 5.6 dB reads " + dial->getLiveText());
    check (std::abs (dial->getLitTicks() - (5.6f / 18.0f * 72.0f + 1.0f)) < 0.3f, "ticks lit: " + juce::String (dial->getLitTicks()));
    hold (-30.0f);
    check (dial->getLitTicks() <= 73.0f && dial->getLiveText() == "GR 30.0", "past the scale: all ticks, the true number");
    test::setBand (w.p, 1, "mode", (float) (int) Mode::compressUp);
    hold (4.2f);
    check (dial->getLiveText() == "Gain +4.2", "lifting reads " + dial->getLiveText());
    hold (0.0f);
    check (dial->getLiveText() == "Gain 0.0" && dial->getLitTicks() <= 0.0f, "nothing lit at rest, reads " + dial->getLiveText());
    test::setBand (w.p, 1, "mode", (float) (int) Mode::expand);
    hold (-3.0f);
    check (dial->getLiveText() == "GR 3.0", "expanding down reads " + dial->getLiveText());
    for (int i = 0; i < 90; ++i) meter (-3.0f);
    check (dial->getLitTicks() <= 0.0f, "a host that stops calling leaves no stale meter");
    test::set (w.p, ids::bypass, 1);
    hold (-3.0f);
    check (dial->getLitTicks() <= 0.0f, "bypassed: nothing lit");
});

static test::Suite footer ("panel footer", []
{
    Window w;
    auto& f = w.e().getFooter();
    const juce::StringArray wanted { ids::phase, ids::slope, ids::quality, juce::String(), ids::inputGain, ids::mix, ids::outputGain, ids::delta, ids::bypass };
    const auto controls = f.getControls();
    for (int i = 0; i < controls.size(); ++i)
        if (auto* c = dynamic_cast<st::ParameterControl*> (controls[i]))
            check (c->getParameter().getParameterID() == wanted[i], "footer control " + juce::String (i) + " = " + wanted[i]);
    for (int i = 1; i < controls.size(); ++i)
        check (controls[i]->getX() >= controls[i - 1]->getRight() - 1, "footer controls do not overlap (" + juce::String (i) + ")");

    const auto phase = items (f.phaseMenu (0));
    check (phase.size() == 3 && phase[0].startsWith ("Zero Latency") && phase[1].startsWith ("Linear Phase") && phase[2].startsWith ("Latency now") && phase[2].endsWith (" ms"),
           "phase menu: " + phase.joinIntoString (" | "));
    check (items (f.analyzerMenu()) == FooterBar::getAnalyzerNames(), "analyser menu");
    for (int m = 0; m < 4; ++m)
    {
        int i = 0;
        const auto menu = f.analyzerMenu();
        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();) if (i++ == m) it.getItem().action();
        check (f.getAnalyzerMode() == m && (int) w.p.uiState.getProperty ("analyzerMode", -1) == m, "analyser mode " + juce::String (m));
    }
    w.e().setAnalyzerMode (1);
    w.open();
    check (w.e().getFooter().getAnalyzerMode() == 1, "the analyser mode is kept for the next window");
    const auto state = w.p.apvts.copyState().toXmlString();
    check (! state.contains ("analyzerMode") && ! state.contains ("selectedBand"), "editor state stays out of presets");

    // what changes the latency is never turned by a stray wheel
    for (int i : { 0, 1, 2 })
    {
        auto* menu = w.e().getFooter().getControls()[i];
        const float before = w.value (wanted[i]);
        for (float by : { 0.25f, -0.25f, -0.25f }) menu->mouseWheelMove (st::testing::mouseEvent (*menu, middle (*menu)), { 0.0f, by, false, false, false });
        check (juce::approximatelyEqual (w.value (wanted[i]), before) == (i != 1), wanted[i] + (i == 1 ? " takes the wheel" : " leaves the wheel alone"));
    }

    auto* bypass = w.e().getFooter().getControls().getLast();
    st::testing::click (*bypass, middle (*bypass));
    check (w.value (ids::bypass) > 0.5f, "bypass switches");

    auto* listen = w.e().getFooter().getControls()[7];
    st::testing::click (*listen, middle (*listen));
    check (w.value (ids::delta) > 0.5f, "a click switches Delta on");
    st::testing::click (*listen, middle (*listen));
    check (w.value (ids::delta) < 0.5f, "and off");
    listen->mouseDown (st::testing::mouseEvent (*listen, middle (*listen)));
    st::pumpMessages (0.6);
    check (w.value (ids::delta) > 0.5f, "pressed and held it is on");
    listen->mouseUp (st::testing::mouseEvent (*listen, middle (*listen)));
    check (w.value (ids::delta) < 0.5f, "until it is let go");
});

static test::Suite menus ("panel menus", []
{
    Window w;
    auto* source = dynamic_cast<PanelMenu*> (w.panel().getControl ("sc_source"));
    auto& mode = *dynamic_cast<PanelMenu*> (w.panel().getControl ("mode"));
    check (source->getText() == "Listens to: Band" && mode.getText() == "Compress", "texts on the tabs");
    auto names = items (source->buildMenu (0));
    check (names == getSourceNames(), "what to listen to: " + names.joinIntoString (" | "));

    // a range that was never set starts as the band's own
    const auto menu = source->buildMenu (0);
    int i = 0;
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();) if (i++ == 1 && it.getItem().action) it.getItem().action();
    w.e().selectBand (3);
    source = dynamic_cast<PanelMenu*> (w.panel().getControl ("sc_source"));
    const auto menu4 = source->buildMenu (0);
    i = 0;
    for (juce::PopupMenu::MenuItemIterator it (menu4); it.next();) if (i++ == 1 && it.getItem().action) it.getItem().action();
    check (std::abs (w.value (ids::band (3, "sc_low")) - 6000.0f) < 5.0f && std::abs (w.value (ids::band (3, "sc_high")) - 16000.0f) < 10.0f, "Custom Range starts as the band's range");
    test::setBand (w.p, 3, "sc_source", 1);
    names = items (source->buildMenu (1));
    check (names.size() == 6 && names[4] == "From 6.00 kHz..." && names[5] == "To 16.0 kHz...", "Custom Range can be typed: " + names.joinIntoString (" | "));
    const auto custom = source->buildMenu (1);
    i = 0;
    for (juce::PopupMenu::MenuItemIterator it (custom); it.next();) if (! it.getItem().isSeparator && i++ == 4) it.getItem().action();
    if (auto* field = st::testing::openField (*source))
    {
        field->setText ("18k", false);
        field->onReturnKey();
        check (std::abs (w.value (ids::band (3, "sc_low")) - 16000.0f / limits::minWidth) < 20.0f, "the low end stays below the high end");
    }
    else check (false, "a text field opens for the range");
    settle();
    i = 0;
    for (juce::PopupMenu::MenuItemIterator it (custom); it.next();) if (! it.getItem().isSeparator && i++ == 4) it.getItem().action();
    if (auto* field = st::testing::openField (*source))
    {
        const float before = w.value (ids::band (3, "sc_low"));
        field->setText ({}, false);
        field->onReturnKey();
        check (juce::exactlyEqual (w.value (ids::band (3, "sc_low")), before), "an emptied field changes nothing");
    }
    else check (false, "a text field opens for the range again");
    settle();

    // every control lies on the glass and none over another
    for (int m = 0; m < 4; ++m)
        for (int s = 0; s < 4; ++s)
        {
            test::setBand (w.p, 3, "mode", (float) m);
            test::setBand (w.p, 3, "sc_source", (float) s);
            w.run (1.0);
            // along the row of tabs every point belongs to one control at most
            auto* sheet = source->getParentComponent();
            int most = 0;
            for (int x = 0; x < sheet->getWidth(); ++x)
            {
                int here = 0;
                for (auto* c : sheet->getChildren())
                {
                    const auto at = juce::Point<int> (x, 20) - c->getPosition();
                    here += c->getLocalBounds().contains (at) && c->hitTest (at.x, at.y) ? 1 : 0;
                }
                most = juce::jmax (most, here);
            }
            check (most == 1, "mode " + juce::String (m) + ", source " + juce::String (s) + ": no tab lies over another");
        }
});

static test::Suite openClose ("panel open close", []
{
    Window w;
    for (int i = 0; i < 30; ++i)
    {
        w.open (i % 3 == 0 ? 0.75f : 1.0f);
        w.e().selectBand (i % 4);
        w.run (0.05);
        if (i % 5 == 0) w.panel().getKnob ("gain")->showTextEntry();
        if (i % 6 == 0) { w.e().openMultiView(); w.run (0.05); check (w.e().getMultiView() != nullptr, "multiview opens"); }
        if (i % 7 == 0) w.e().selectBand (-1);
        w.ed.reset();
        test::runMusic (w.p, 1);
    }
    settle();
    check (w.ed == nullptr, "opened and closed 30 times");   // leaks are reported by the leak detector at exit (debug) / `leaks`
});

static test::Suite paintTime ("panel paint time", []
{
    Window w;
    // The whole window at 2x, and the same without panel, glass and footer: the difference is this part's share.
    juce::Image img (juce::Image::ARGB, 2 * StMbEditor::designWidth, 2 * StMbEditor::designHeight, true);
    struct Times { double average, worst; };
    auto measure = [&] (bool withPanel, bool switching) -> Times
    {
        w.panel().setVisible (withPanel);
        w.e().getFooter().setVisible (withPanel);
        double sum = 0.0, worst = 0.0;
        constexpr int frames = 240;
        for (int i = -20; i < frames; ++i)
        {
            test::runMusic (w.p, 2);
            if (switching && i % 20 == 0) w.e().selectBand ((i / 20 + 40) % 4);
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            if (withPanel) w.e().stepFrame (1.0 / 60.0);
            else w.e().getDisplay().tick (1.0 / 60.0);
            {
                juce::Graphics g (img);
                g.addTransform (juce::AffineTransform::scale (2.0f));
                w.e().paintEntireComponent (g, true);
            }
            const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
            if (i < 0) continue;
            sum += ms;
            worst = juce::jmax (worst, ms);
        }
        return { sum / frames, worst };
    };
    const auto all = measure (true, false), change = measure (true, true);
    w.panel().setVisible (false);
    for (auto* c : w.panel().getParentComponent()->getChildren()) if (dynamic_cast<st::FrostPane*> (c) != nullptr) c->setVisible (false);
    const auto rest = measure (false, false);
    std::cout << "  window at 2x: average " << all.average << " ms, worst " << all.worst << " ms; while bands change: average " << change.average << " ms, worst " << change.worst
              << " ms; without panel and footer: average " << rest.average << " ms" << std::endl;
    check (all.average - rest.average < 4.0 * st::paintTimeSlack(), "the panel's share stays under 4 ms (" + juce::String (all.average - rest.average, 2) + ")");
    check (change.average - rest.average < 6.0 * st::paintTimeSlack(), "also while bands change (" + juce::String (change.average - rest.average, 2) + ")");
});
