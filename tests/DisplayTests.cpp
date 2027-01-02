// What the display does: the band actions, every mouse and key gesture, and that nothing is painted while nothing moves.
#include "Harness.h"
#include "DisplayStill.h"
#include <st_shell/testing/st_gestures.h>

using namespace stmb;
using test::check;
using Spot = juce::Point<float>;

namespace
{
    bool close (float a, float b, float e = 0.02f) { return std::abs (a - b) <= e; }
    bool closeHz (float a, float b) { return std::abs (std::log2 (a / b)) < 0.02f; }

    /** Counts host gestures: every one that opens has to close, and no value may change outside of one. */
    struct Host : juce::AudioProcessorListener
    {
        explicit Host (StMbProcessor& proc) : p (proc) { p.addListener (this); }
        ~Host() override { p.removeListener (this); }
        void audioProcessorParameterChanged (juce::AudioProcessor*, int i, float) override { if (open.count (i) == 0 && ! p.undoManager.isPerformingUndoRedo()) ++loose; }
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int i) override { if (! open.insert (i).second) ++bad; ++gestures; }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int i) override { if (open.erase (i) == 0) ++bad; }
        bool clean() const { return open.empty() && bad == 0 && loose == 0; }
        void reset() { gestures = loose = bad = 0; }
        StMbProcessor& p;
        std::set<int> open;
        int gestures = 0, loose = 0, bad = 0;
    };

    void put (StMbProcessor& p, int b, float lo, float hi, float gain = 0.0f)
    {
        test::setBand (p, b, "used", 1);
        test::setBand (p, b, "low", lo);
        test::setBand (p, b, "high", hi);
        test::setBand (p, b, "gain", gain);
    }

    std::vector<float> values (StMbProcessor& p)
    {
        std::vector<float> v;
        for (auto* prm : p.getParameters()) v.push_back (prm->getValue());
        return v;
    }
    int changed (const std::vector<float>& a, const std::vector<float>& b)
    {
        int n = 0;
        for (size_t i = 0; i < a.size(); ++i) n += std::abs (a[i] - b[i]) > 1.0e-5f ? 1 : 0;
        return n;
    }

    /** An open window without a screen. */
    struct Window
    {
        explicit Window (const std::function<void (StMbProcessor&)>& setup = {})
        {
            p.setPlayConfigDetails (2, 2, 48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            if (setup) setup (p);
            p.applyPendingChanges();
            p.apvts.copyState();
            p.undoManager.clearUndoHistory();
            ed.reset (p.createEditor());
            e().setSize (StMbEditor::designWidth, StMbEditor::designHeight);
            e().driveFramesManually();
            run();
        }
        StMbEditor& e() { return dynamic_cast<StMbEditor&> (*ed); }
        BandDisplay& d() { return e().getDisplay(); }
        BandSettings band (int b) { return p.getBandSettings (b); }
        void run (int frames = 60) { for (int i = 0; i < frames; ++i) e().stepFrame (1.0 / 60.0); }
        void hover (Spot at) { d().mouseMove (st::testing::mouseEvent (d(), at)); run(); }
        void click (Spot at, int mods = 0) { st::testing::click (d(), at, mods); run(); }
        void doubleClick (Spot at) { st::testing::doubleClick (d(), at); run(); }
        /** Press, move in small steps, release. */
        void drag (Spot from, Spot by, int mods = 0, int steps = 20)
        {
            d().mouseDown (st::testing::mouseEvent (d(), from, 1, mods));
            for (int i = 1; i <= steps; ++i)
            {
                d().mouseDrag (st::testing::mouseEvent (d(), from + by * ((float) i / (float) steps), 1, mods));
                run (1);
            }
            d().mouseUp (st::testing::mouseEvent (d(), from + by, 1, mods));
            run();
        }
        void wheel (Spot at, float by, int mods = 0)
        {
            juce::MouseWheelDetails w { 0.0f, by, false, false, false };
            d().mouseWheelMove (st::testing::mouseEvent (d(), at, 1, mods), w);
            run();
        }
        bool key (int code) { const bool used = d().keyPressed (juce::KeyPress (code)); run(); return used; }
        bool undo() { p.apvts.copyState(); const bool ok = p.undoManager.undo(); run(); return ok; }

        StMbProcessor p;
        std::unique_ptr<juce::AudioProcessorEditor> ed;
    };

    float x (float hz) { return BandDisplay::xForHz (hz); }
    constexpr int cmd = juce::ModifierKeys::commandModifier, shift = juce::ModifierKeys::shiftModifier, alt = juce::ModifierKeys::altModifier;

    bool runItem (const juce::PopupMenu& menu, const juce::String& name)
    {
        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
            if (const auto& item = it.getItem(); item.text == name && item.isEnabled && item.action) { item.action(); return true; }
        return false;
    }
}

//==============================================================================
static test::Suite bandActions ("band actions", []
{
    StMbProcessor p;
    Host host (p);
    BandActions a (p);
    auto s = [&p] (int b) { return p.getBandSettings (b); };
    auto undo = [&p] { p.apvts.copyState(); return p.undoManager.undo(); };

    check (a.getGaps().size() == 1 && a.getOrder().empty(), "no bands: one gap");
    check (a.addBand (1000.0f) == 0 && close (std::log2 (s (0).highHz / s (0).lowHz), 2.0f) && closeHz (std::sqrt (s (0).lowHz * s (0).highHz), 1000.0f), "a new band is two octaves around the place");
    check (a.addBand (1000.0f) == -1, "no band inside a band");
    check (a.addBand (30.0f) == 1 && juce::exactlyEqual (s (1).lowHz, limits::freqMin), "at the window's end it starts there");
    check (a.addBand (20000.0f) == 2 && juce::exactlyEqual (s (2).highHz, limits::freqMax), "and at the other end");
    check (a.getGaps().size() == 2, "two gaps left");
    check (a.getOrder() == std::vector<int> ({ 1, 0, 2 }), "order follows the frequencies");
    test::setBand (p, 1, "high", 200.0f);
    p.apvts.copyState();
    host.reset();
    const int fills = a.addBand (300.0f);
    check (fills == 3 && a.joinedBelow (3) == 1 && a.joinedAbove (3) == 0 && a.joinedAbove (1) == 3, "a band that fills its gap is joined to both neighbours");
    check (host.clean() && host.gestures > 0, "host gestures open and close around every change");

    auto before = values (p);
    check (undo() && ! p.isBandUsed (3) && p.isBandUsed (2), "adding is one undo step");
    p.undoManager.redo();
    check (changed (before, values (p)) == 0, "and comes back with redo");

    test::setBand (p, 3, "gain", 4.5f);
    test::setBand (p, 3, "ratio", 7.0f);
    test::setBand (p, 3, "solo", 1.0f);
    p.apvts.copyState();
    host.reset();
    before = values (p);
    const float edge = std::sqrt (s (3).lowHz * s (3).highHz), high = s (3).highHz;
    const int part = a.splitBand (3, edge);
    check (part == 4 && closeHz (s (3).highHz, edge) && closeHz (s (4).lowHz, edge) && closeHz (s (4).highHz, high) && a.joinedAbove (3) == 4, "split: two joined halves");
    check (close (s (4).gainDb, 4.5f) && a.copySettings (3) == a.copySettings (4), "both have the same settings");
    check (undo() && changed (before, values (p)) <= (int) ids::bandSuffixes.size() && ! p.isBandUsed (4) && closeHz (s (3).highHz, high), "splitting is one undo step");
    p.undoManager.redo();

    before = values (p);
    a.separate (3);
    check (a.joinedAbove (3) == -1 && s (3).highHz < s (4).lowHz && changed (before, values (p)) == 2, "pull apart opens a gap, changes two edges");
    a.join (3);
    check (a.joinedAbove (3) == 4 && closeHz (s (3).highHz, edge), "join meets in the middle");
    check (undo() && a.joinedAbove (3) == -1 && undo() && a.joinedAbove (3) == 4, "one undo step each");

    a.removeBand (3);
    check (! p.isBandUsed (3) && ! s (3).solo, "removing also ends its solo");
    check (undo() && p.isBandUsed (3) && s (3).solo, "one undo step");
    check (host.clean(), "host gestures stay balanced");

    const auto text = a.copySettings (3);
    const float lo = s (0).lowHz;
    check (a.pasteSettings (0, text) && close (s (0).gainDb, 4.5f) && juce::exactlyEqual (s (0).lowHz, lo), "paste takes the settings, not the place");
    check (! a.pasteSettings (0, "hello"), "other text does nothing");
    check (! a.pasteSettings (0, "<STMBBand ratio="), "nor does half a text");
    check (! a.pasteSettings (7, text), "nor an unused band");
    // what came after 0.1.8 goes along too, and is not left over from before
    check (close (s (0).link, 0.5f), "a new band links its channels by half");
    a.setValue (0, "release", 5.0f, "Release");
    a.setValue (0, "release_fast", 0.3f, "Release");
    const auto fast = a.copySettings (0);
    a.setValue (0, "release_fast", 5.0f, "Release");
    check (a.pasteSettings (0, fast) && close (s (0).releaseMs, 0.3f), "a release below 5 ms is copied and pasted");
    check (a.pasteSettings (0, "<STMBBand release=\"5\"/>") && close (s (0).releaseMs, 5.0f), "settings copied by 0.1.8 have none");
    a.pasteSettings (0, fast);
    if (const int upper = a.splitBand (0, std::sqrt (s (0).lowHz * s (0).highHz)); upper >= 0)
    {
        check (close (s (upper).releaseMs, 0.3f) && close (s (upper).link, s (0).link), "both parts of a split band have it");
        undo();
    }
    else check (false, "the band can be split");
    a.pasteSettings (0, "<STMBBand gain=\"900\" range=\"nan\"/>");
    check (s (0).gainDb <= limits::gainMax && std::isfinite (s (0).rangeDb), "values out of range are limited");

    while (a.addBand (a.getGaps().empty() ? 1.0f : std::sqrt (a.getGaps()[0].lowHz * a.getGaps()[0].highHz)) >= 0) {}
    for (int b = 0; b < kMaxBands && a.splitBand (b, std::sqrt (s (b).lowHz * s (b).highHz)) >= 0; ++b) {}
    check ((int) a.getOrder().size() == kMaxBands && a.addBand (50.0f) == -1 && a.splitBand (0, std::sqrt (s (0).lowHz * s (0).highHz)) == -1, "eight bands and no more");
    check (a.joinedAbove (-1) == -1 && a.joinedBelow (99) == -1, "bands that do not exist are no neighbours");
    a.removeBand (-1);
    a.removeBand (99);
    a.separate (99);
    a.join (-1);
    check ((int) a.getOrder().size() == kMaxBands, "and asking for them does nothing");
});

static test::Suite bandChaos ("band actions with automation", []
{
    StMbProcessor p;
    Host host (p);
    BandActions a (p);
    juce::Random r (7);
    int wrong = 0, overlaps = 0, narrow = 0, undoWrong = 0, calls = 0;
    for (int round = 0; round < 400; ++round)
    {
        // bands in any order, over each other, or inside out
        for (int b = 0; b < kMaxBands; ++b)
        {
            test::setBand (p, b, "used", r.nextFloat() < 0.6f ? 1.0f : 0.0f);
            test::setBand (p, b, "low", 20.0f * std::exp2 (r.nextFloat() * 9.9f));
            test::setBand (p, b, "high", 20.0f * std::exp2 (r.nextFloat() * 9.9f));
        }
        p.apvts.copyState();
        host.reset();
        const auto before = values (p);
        const int b = r.nextInt (kMaxBands), what = r.nextInt (5);
        const float hz = 20.0f * std::exp2 (r.nextFloat() * 9.96f);
        const int partner = what == 3 ? a.joinedAbove (b) : a.neighbourAbove (b);
        std::set<int> mayChange { b };
        int added = -1;
        if (what == 0) { added = a.addBand (hz); mayChange = { added }; }
        if (what == 1) a.removeBand (b);
        if (what == 2) { added = a.splitBand (b, hz); mayChange.insert (added); }
        if (what == 3) { a.separate (b); mayChange.insert (partner); }
        if (what == 4) { a.join (b); mayChange.insert (partner); }
        const auto after = values (p);
        for (int i = 0; i < kMaxBands; ++i)
            if (mayChange.count (i) == 0)
                for (const auto& suffix : ids::bandSuffixes)
                {
                    const auto n = (size_t) p.param (ids::band (i, suffix)).getParameterIndex();
                    if (! juce::exactlyEqual (before[n], after[n])) ++wrong;
                }
        if (what == 0 && added >= 0)
            for (int i = 0; i < kMaxBands; ++i)
            {
                const auto n = p.getBandSettings (added), o = p.getBandSettings (i);
                if (i != added && o.used && n.lowHz < o.highHz * 0.999f && o.lowHz < n.highHz * 0.999f) ++overlaps;
            }
        if (added >= 0 && p.getBandSettings (added).highHz < p.getBandSettings (added).lowHz * limits::minWidth * 0.998f) ++narrow;
        if (changed (before, after) > 0)
        {
            ++calls;
            p.apvts.copyState();
            p.undoManager.undo();
            if (changed (before, values (p)) > 0) ++undoWrong;
        }
        if (! host.open.empty() || host.bad > 0) ++wrong;
    }
    check (calls > 100, "most calls do something (" + juce::String (calls) + ")");
    check (wrong == 0, "only the bands asked for change, gestures stay balanced (" + juce::String (wrong) + ")");
    check (overlaps == 0, "a new band never overlaps another (" + juce::String (overlaps) + ")");
    check (narrow == 0, "no band gets too narrow (" + juce::String (narrow) + ")");
    check (undoWrong == 0, "every call is one undo step (" + juce::String (undoWrong) + ")");
});

//==============================================================================
static test::Suite geometry ("display scales", []
{
    float worst = 0.0f, worstHz = 0.0f, last = 1.0e9f;
    bool falls = true;
    for (float db = -60.0f; db <= 60.0f; db += 0.25f)
    {
        const float y = BandDisplay::yForDb (db);
        falls = falls && y < last;
        last = y;
        if (std::abs (db) <= 48.0f) worst = juce::jmax (worst, std::abs (BandDisplay::dbForY (y) - db));
    }
    for (float hz = 20.0f; hz <= 20000.0f; hz *= 1.1f) worstHz = juce::jmax (worstHz, std::abs (BandDisplay::hzForX (BandDisplay::xForHz (hz)) / hz - 1.0f));
    check (falls && worst < 0.02f, "dB to y and back (" + juce::String (worst, 4) + " dB off)");
    check (worstHz < 0.001f, "Hz to x and back");
    check (close (BandDisplay::yForDb (0.0f) - BandDisplay::yForDb (1.0f), 9.6f, 0.1f), "9.6 px per dB around 0");
    std::cout << "  y at +24, +36, +48, -24, -48 dB: " << BandDisplay::yForDb (24.0f) << ", " << BandDisplay::yForDb (36.0f) << ", " << BandDisplay::yForDb (48.0f) << ", " << BandDisplay::yForDb (-24.0f) << ", " << BandDisplay::yForDb (-48.0f) << std::endl;
    check (BandDisplay::yForDb (24.0f) > 24.0f && BandDisplay::yForDb (-48.0f) < 470.0f, "the largest settings stay in the picture");
});

static test::Suite selecting ("display selection", []
{
    Window w (test::designState);
    std::vector<int> told;
    auto forward = w.d().onSelectionChanged;
    w.d().onSelectionChanged = [&] (int b) { told.push_back (b); if (forward) forward (b); };
    const auto before = values (w.p);

    w.click (w.d().getPillBounds (0).getCentre());
    check (w.d().getSelectedBand() == 0 && told == std::vector<int> ({ 0 }), "click on a pill selects");
    w.click ({ x (3500.0f), 300.0f });
    check (w.d().getSelectedBand() == 2, "click inside a band selects");
    w.click ({ x (140.0f), 300.0f });
    check (w.d().getSelectedBand() == -1 && told.back() == -1, "click on empty space selects none");
    w.e().selectBand (1);
    check (told.size() == 3 && w.d().getSelectedBand() == 1, "selecting from outside is not told back");
    w.run();
    check (w.key (juce::KeyPress::escapeKey) && w.d().getSelectedBand() == -1, "Esc selects none");
    check (! w.key (juce::KeyPress::escapeKey) && ! w.key (juce::KeyPress::deleteKey), "keys with nothing to do are passed on");
    check (changed (before, values (w.p)) == 0, "selecting changes no value");

    w.click (w.d().getPillBounds (3).getCentre());
    test::setBand (w.p, 3, "used", 0.0f);
    w.run();
    check (w.d().getSelectedBand() == -1, "a band the host removes is no longer selected");
});

static test::Suite pills ("display pill gestures", []
{
    Window w (test::designState);
    Host host (w.p);
    const float gain = w.band (1).gainDb, lo = w.band (1).lowHz, hi = w.band (1).highHz;
    const auto pill = [&w] { return w.d().getPillBounds (1).getCentre(); };
    w.drag (pill(), { 0.0f, -38.0f });
    check (w.band (1).gainDb > gain + 2.5f && w.band (1).gainDb < gain + 5.0f, "drag up = more gain (" + juce::String (w.band (1).gainDb - gain, 2) + " dB for 38 px)");
    check (juce::exactlyEqual (w.band (1).lowHz, lo) && juce::exactlyEqual (w.band (1).highHz, hi), "the band stays in place");
    check (host.clean() && host.gestures == 1, "one host gesture");
    check (w.undo() && close (w.band (1).gainDb, gain), "one undo step");

    w.drag (pill(), { 3.0f, -38.0f }, shift);
    const float fine = w.band (1).gainDb - gain;
    check (fine > 0.3f && fine < 1.0f, "Shift is fine (" + juce::String (fine, 2) + " dB)");
    w.undo();

    // sideways
    const float width = std::log2 (hi / lo);
    w.drag (pill(), { 20.0f, 1.0f });
    check (w.band (1).lowHz > lo * 1.05f && close (std::log2 (w.band (1).highHz / w.band (1).lowHz), width, 0.005f), "sideways moves the band and keeps its width");
    check (close (w.band (1).gainDb, gain), "the gain stays");
    w.drag (pill(), { 400.0f, 0.0f });
    check (closeHz (w.band (1).highHz, w.band (2).lowHz) && close (std::log2 (w.band (1).highHz / w.band (1).lowHz), width, 0.005f) && BandActions (w.p).joinedAbove (1) == 2,
           "it stops at its neighbour, joined");
    w.drag (pill(), { -600.0f, 0.0f });
    check (BandActions (w.p).joinedBelow (1) == 0 && close (std::log2 (w.band (1).highHz / w.band (1).lowHz), width, 0.005f), "and at the one below");
    check (w.undo() && w.undo() && w.undo() && closeHz (w.band (1).lowHz, lo), "each drag is one undo step");

    // both ways in one drag
    const auto from = pill();
    w.d().mouseDown (st::testing::mouseEvent (w.d(), from));
    for (int i = 1; i <= 20; ++i) w.d().mouseDrag (st::testing::mouseEvent (w.d(), from + Spot (0.0f, -2.0f * (float) i)));
    for (int i = 1; i <= 20; ++i) w.d().mouseDrag (st::testing::mouseEvent (w.d(), from + Spot (2.0f * (float) i, -40.0f)));
    w.d().mouseUp (st::testing::mouseEvent (w.d(), from + Spot (40.0f, -40.0f)));
    w.run();
    check (w.band (1).gainDb > gain + 2.5f && w.band (1).lowHz > lo * 1.05f, "a clear move the other way takes that up too");
    check (w.undo() && close (w.band (1).gainDb, gain) && closeHz (w.band (1).lowHz, lo) && host.clean(), "still one undo step");

    w.drag (pill(), { 1.0f, 1.0f });
    check (close (w.band (1).gainDb, gain) && closeHz (w.band (1).lowHz, lo), "a click with a shaky hand changes nothing");

    const float threshold = w.band (1).thresholdDb;
    w.drag (pill(), { 0.0f, -30.0f }, alt);
    check (close (w.band (1).thresholdDb, juce::jmin (0.0f, threshold + 3.0f), 0.02f) && close (w.band (1).gainDb, gain), "Alt-drag = threshold, as slowly as its dial");
    w.undo();
    check (close (w.band (1).thresholdDb, threshold), "one undo step");

    w.drag (pill(), { 30.0f, 1.0f }, alt);
    check (close (w.band (1).gainDb, gain) && close (w.band (1).thresholdDb, threshold), "an Alt-drag that goes sideways is neither that nor a click");

    // Shift in the middle: no jump, and a fifth from there on
    {
        const auto at = pill();
        w.d().mouseDown (st::testing::mouseEvent (w.d(), at));
        for (int i = 1; i <= 20; ++i) w.d().mouseDrag (st::testing::mouseEvent (w.d(), at + Spot (0.0f, -(float) i)));
        const float half = w.band (1).gainDb;
        w.d().mouseDrag (st::testing::mouseEvent (w.d(), at + Spot (0.0f, -20.0f), 1, shift));
        check (close (w.band (1).gainDb, half, 0.011f), "Shift pressed on the way makes no jump");
        w.d().mouseDrag (st::testing::mouseEvent (w.d(), at + Spot (0.0f, -40.0f), 1, shift));
        w.d().mouseUp (st::testing::mouseEvent (w.d(), at + Spot (0.0f, -40.0f), 1, shift));
        const float slow = w.band (1).gainDb - half, want = BandDisplay::dbForY (BandDisplay::yForDb (half) - 4.0f) - half;
        check (close (slow, want, 0.011f), "and 20 px are 4 from there on (" + juce::String (slow, 2) + " dB, " + juce::String (want, 2) + " wanted)");
        w.run();
        w.undo();
    }

    const float range = w.band (1).rangeDb;
    w.wheel (pill(), 0.25f);
    w.wheel ({ x (450.0f), 300.0f }, 0.25f);
    check (close (w.band (1).rangeDb - range, 0.4f, 0.011f), "wheel over a band = range, 0.2 dB a notch");
    check (w.undo() && close (w.band (1).rangeDb, range), "one turn = one undo step");
    w.wheel (pill(), 0.25f, shift);
    check (close (w.band (1).rangeDb - range, 0.05f, 0.011f), "a quarter of it with Shift");
    w.d().mouseWheelMove (st::testing::mouseEvent (w.d(), pill()), { 0.0f, 0.5f, false, true, true });
    check (close (w.band (1).rangeDb - range, 0.05f, 0.011f), "nothing after the fingers have left the trackpad");
    w.undo();
    const auto before = values (w.p);
    w.wheel ({ x (140.0f), 300.0f }, 0.25f);
    check (changed (before, values (w.p)) == 0, "wheel beside the bands does nothing");
    check (host.clean(), "host gestures are balanced");

    w.drag (pill(), { 0.0f, -900.0f });
    check (close (w.band (1).gainDb, limits::gainMax), "the gain ends at its limit");
    w.drag (pill(), { 0.0f, 1500.0f });
    check (close (w.band (1).gainDb, -limits::gainMax), "both ways");
});

static test::Suite edges ("display edge gestures", []
{
    Window w (test::designState);
    Host host (w.p);
    BandActions a (w.p);
    const auto s = w.band (1);
    w.click (w.d().getPillBounds (1).getCentre());
    check (! w.d().getGripBounds (1, true).isEmpty(), "the selected band has grips");
    w.drag (w.d().getGripBounds (1, true).getCentre(), { -40.0f, 5.0f });
    check (closeHz (w.band (1).highHz, BandDisplay::hzForX (x (s.highHz) - 40.0f)) || std::abs (x (w.band (1).highHz) - x (s.highHz) + 40.0f) < 4.0f, "a grip moves its edge");
    check (juce::exactlyEqual (w.band (1).lowHz, s.lowHz) && host.clean() && host.gestures == 1, "only that one, one host gesture");
    check (w.undo() && closeHz (w.band (1).highHz, s.highHz), "one undo step");

    // an edge line away from the gain line, of a band that is not selected
    const float edge = x (w.band (0).highHz), next = x (w.band (1).lowHz);
    w.drag ({ edge, 400.0f }, { next - edge - 4.0f, 0.0f });
    check (a.joinedAbove (0) == 1 && w.d().getSelectedBand() == 0, "an edge close to the neighbour's snaps to it and joins");
    w.drag ({ x (w.band (0).highHz), 400.0f }, { 25.0f, 0.0f });
    check (a.joinedAbove (0) == 1 && w.band (0).highHz > s.lowHz * 1.1f, "dragging the shared edge moves both");
    w.undo();
    check (closeHz (w.band (0).highHz, s.lowHz) && closeHz (w.band (1).lowHz, s.lowHz), "one undo step for both");
    w.undo();

    w.drag ({ x (w.band (0).highHz), 400.0f }, { 700.0f, 0.0f });
    check (w.band (0).highHz <= w.band (1).lowHz * 1.0001f, "an edge never passes its neighbour");
    w.undo();
    w.drag ({ x (w.band (0).highHz), 400.0f }, { -700.0f, 0.0f });
    check (w.band (0).highHz >= w.band (0).lowHz * limits::minWidth * 0.999f, "nor its own other edge");
    w.undo();

    // joint
    check (a.joinedAbove (2) == 3 && ! w.d().getJointBounds (2).isEmpty(), "joined bands have a button");
    const float shared = w.band (2).highHz;
    w.drag (w.d().getJointBounds (2).getCentre(), { 30.0f, 0.0f });
    check (a.joinedAbove (2) == 3 && w.band (2).highHz > shared * 1.1f, "dragging it moves both");
    w.undo();
    w.doubleClick (w.d().getJointBounds (2).getCentre());
    check (a.joinedAbove (2) == -1 && w.band (2).highHz < w.band (3).lowHz && w.p.isBandUsed (4) == false, "a click pulls them apart, a quick second click adds nothing");
    check (w.undo() && a.joinedAbove (2) == 3, "one undo step");
    check (host.clean(), "host gestures are balanced");

    // out to the ends of the window: open
    w.drag ({ x (w.band (0).lowHz), 400.0f }, { -400.0f, 0.0f });
    check (juce::exactlyEqual (w.band (0).lowHz, limits::freqMin), "an edge dragged to the window's end is open there");
    w.drag ({ x (w.band (3).highHz), 400.0f }, { 400.0f, 0.0f });
    check (w.band (3).highHz >= limits::freqMax, "at the other end too");
});

/** Pills, edges and the ends of the listening range answer like knobs: type, reset, menu, wheel. */
static test::Suite handles ("display handles like knobs", []
{
    // the host is asked for its items when a parameter's menu is made: so it can be seen without opening one
    struct HostContext : juce::AudioProcessorEditorHostContext
    {
        std::unique_ptr<juce::HostProvidedContextMenu> getContextMenuForParameter (const juce::AudioProcessorParameter* q) const override
        {
            asked = dynamic_cast<const juce::AudioProcessorParameterWithID*> (q)->paramID;
            return {};
        }
        mutable juce::String asked;
    } context;
    Window w ([] (StMbProcessor& p)
    {
        test::designState (p);
        test::setBand (p, 1, "sc_source", (float) Source::custom);
        test::setBand (p, 1, "sc_low", 500.0f);
        test::setBand (p, 1, "sc_high", 2000.0f);
    });
    w.ed->setHostContext (&context);
    Host host (w.p);
    BandActions a (w.p);
    auto& d = w.d();
    const auto line = [] (float hz) { return Spot (x (hz), 400.0f); };
    const auto value = [&w] (const char* id) { return w.p.apvts.getRawParameterValue (id)->load(); };
    struct Case { const char *name, *id, *partner; std::function<Spot()> at; float usual; const char* text; float typed; const char* tooFar; float end; };
    const Case cases[] = {
        { "a pill",                       "b2_gain",    nullptr,  [&] { return d.getPillBounds (1).getCentre(); }, 0.0f, "-3,5", -3.5f, "99", 24.0f },
        { "another band's pill",          "b1_gain",    nullptr,  [&] { return d.getPillBounds (0).getCentre(); }, 0.0f, "4 dB", 4.0f, "-99", -24.0f },
        { "the line where a band ends",   "b1_high",    nullptr,  [&] { return line (110.0f); }, 128.0f, "150", 150.0f, "5k", 200.0f },
        { "the line where a band begins", "b2_low",     nullptr,  [&] { return line (200.0f); }, 300.0f, "0,4 kHz", 400.0f, "20", 110.0f },
        { "a grip",                       "b2_high",    nullptr,  [&] { return d.getGripBounds (1, true).getCentre(); }, 800.0f, "1.5k", 1500.0f, "20", 200.0f * limits::minWidth },
        { "the line between two bands",   "b3_high",    "b4_low", [&] { return line (6000.0f); }, std::sqrt (2400.0f * 16000.0f), "5k", 5000.0f, "20k", 16000.0f / limits::minWidth },
        { "the last line",                "b4_high",    nullptr,  [&] { return line (16000.0f); }, 20000.0f, "12k", 12000.0f, "20k", 20000.0f },
        { "the listening range's low end",  "b2_sc_low",  nullptr, [&] { return Spot (d.getListenBounds().getX(), d.getListenBounds().getCentreY()); }, 200.0f, "300", 300.0f, "9k", 2000.0f / limits::minWidth },
        { "the listening range's high end", "b2_sc_high", nullptr, [&] { return Spot (d.getListenBounds().getRight(), d.getListenBounds().getCentreY()); }, 1200.0f, "3k", 3000.0f, "20", 500.0f * limits::minWidth } };
    const auto start = values (w.p);
    for (const auto& c : cases)
    {
        const juce::String name (c.name), id (c.id);
        const float before = value (c.id);
        const bool hz = ! id.contains ("gain");
        const auto fresh = [&] { st::ValueEntry::closeAny(); st::pumpMessages (0.01); w.e().selectBand (1); w.run(); w.p.apvts.copyState(); w.p.undoManager.clearUndoHistory(); host.reset(); };     // (an undone frequency can come back a rounding off, which the state takes as a change of its own)
        const auto is = [&] (float want) { return (hz ? closeHz (value (c.id), want) : close (value (c.id), want)) && (c.partner == nullptr || juce::exactlyEqual (value (c.partner), value (c.id))); };
        const auto back = [&] { return w.undo() && ! w.p.undoManager.canUndo() && changed (start, values (w.p)) == 0; };
        for (const int mods : { cmd, alt })
        {
            fresh();
            w.click (c.at(), mods);
            check (is (c.usual) && changed (start, values (w.p)) == (c.partner != nullptr ? 2 : 1), name + (mods == cmd ? ": Cmd" : ": Alt") + "-click resets it (" + juce::String (value (c.id), 2) + ")");
            check (back() && host.clean(), name + ": one undo step");
        }
        fresh();
        const auto there = c.at();
        const auto second = st::testing::mouseEvent (d, there, 2, cmd);
        w.click (there, cmd);
        d.mouseDown (second);
        d.mouseUp (second);
        d.mouseDoubleClick (second);
        w.run();
        check (st::testing::openField (d) == nullptr && is (c.usual) && back(), name + ": two quick resets open no field and reset nothing else");

        for (const bool far : { false, true })
        {
            fresh();
            w.doubleClick (c.at());
            auto* field = st::testing::openField (d);
            check (field != nullptr && is (before) && d.getLocalBounds().withRight ((int) BandRaster::right + 1).contains (field->getBounds()), name + ": a double-click opens a field and changes nothing");
            if (field == nullptr) continue;
            field->setText (far ? c.tooFar : c.text, false);
            field->onReturnKey();
            w.run();
            check (is (far ? c.end : c.typed), name + ": " + (far ? c.tooFar : c.text) + " typed is " + juce::String (value (c.id), 2));
            check (is (before) || (back() && host.clean()), name + ": typing is one undo step");
        }
        fresh();
        w.doubleClick (c.at());
        for (const bool emptied : { false, true })
        {
            if (auto* field = st::testing::openField (d)) { if (emptied) field->setText ({}, false); field->onReturnKey(); }
            check (changed (start, values (w.p)) == 0 && ! w.p.undoManager.canUndo(), name + (emptied ? ": an emptied" : ": an untouched") + " field changes nothing");
            fresh();
            w.doubleClick (c.at());
        }

        // the wheel: a notch is the family's, however often, and one undo step
        fresh();
        auto& q = w.p.param (id);
        const float from = q.getValue();
        const int mods = hz ? 0 : cmd;
        const auto at = c.at();
        for (int i = 0; i < 4; ++i) w.wheel (at, -0.25f, mods);
        float want = from;
        for (int i = 0; i < 4; ++i) want = st::feel::wheelTarget (q, want, -1.0f);
        check (std::abs (q.getValue() - want) < 0.001f && (c.partner == nullptr || juce::exactlyEqual (value (c.partner), value (c.id))), name + ": four notches turn it (" + juce::String (before, 2) + " to " + juce::String (value (c.id), 2) + ")");
        st::WheelTurn::endAny();
        check (back() && host.clean(), name + ": one turn is one undo step");
    }

    // turned against its neighbour an edge stops there, joined, and doesn't take that along
    w.e().selectBand (1);
    w.run();
    for (int i = 0; i < 40; ++i) w.wheel (line (110.0f), 0.25f);
    check (a.joinedAbove (0) == 1 && closeHz (w.band (1).lowHz, 200.0f), "the wheel stops an edge at its neighbour (" + juce::String (w.band (0).highHz, 1) + ")");
    st::WheelTurn::endAny();
    w.undo();

    // a value still in its field counts before the next handle is taken: an edge stops at where its neighbour has gone
    for (int how = 0; how < 3; ++how)
    {
        st::ValueEntry::closeAny();
        w.run();
        w.p.apvts.copyState();
        w.p.undoManager.clearUndoHistory();
        w.doubleClick (how == 2 ? d.getPillBounds (1).getCentre() : line (110.0f));
        auto* field = st::testing::openField (d);
        check (field != nullptr, "a field");
        if (field == nullptr) break;
        field->setText (how == 2 ? "6" : "150", false);
        if (how == 0) w.drag (line (200.0f), { x (100.0f) - x (200.0f), 0.0f });
        else if (how == 1) for (int i = 0; i < 40; ++i) w.wheel (line (200.0f), -0.25f);
        else w.drag (d.getPillBounds (1).getCentre(), { 0.0f, 20.0f });
        if (how == 2) check (w.band (1).gainDb < 5.0f && w.band (1).gainDb > 3.0f, "a pill is dragged on from the gain that was typed (" + juce::String (w.band (1).gainDb, 2) + ")");
        else check (closeHz (w.band (0).highHz, 150.0f) && closeHz (w.band (1).lowHz, 150.0f), juce::String (how == 0 ? "dragged" : "turned") + " against an edge just typed it stops there (" + juce::String (w.band (1).lowHz, 1) + ")");
        st::WheelTurn::endAny();
        check (w.undo() && w.undo() && changed (start, values (w.p)) == 0, "two undo steps");
    }

    // the whole listening range has two values, so there is nothing to type
    const auto bar = [&] { return d.getListenBounds().getCentre(); };
    for (int how = 0; how < 3; ++how)
    {
        w.p.undoManager.clearUndoHistory();
        if (how == 0) w.doubleClick (bar()); else w.click (bar(), how == 1 ? cmd : alt);
        check (closeHz (w.band (1).scLowHz, 200.0f) && closeHz (w.band (1).scHighHz, 1200.0f) && st::testing::openField (d) == nullptr, "the whole listening range goes back to the band's own");
        check (w.undo() && closeHz (w.band (1).scLowHz, 500.0f) && closeHz (w.band (1).scHighHz, 2000.0f) && ! w.p.undoManager.canUndo(), "one undo step");
    }
    w.click (w.d().getJointBounds (2).getCentre(), cmd);
    check (a.joinedAbove (2) == 3 && closeHz (w.band (2).highHz, std::sqrt (2400.0f * 16000.0f)), "Cmd-click on the button of two bands puts their edge in the middle, and leaves them joined");
    w.undo();

    // the band goes while its value is typed
    w.doubleClick (d.getPillBounds (0).getCentre());
    test::setBand (w.p, 0, "used", 0);
    if (auto* field = st::testing::openField (d))
    {
        field->setText ("7", false);
        field->onReturnKey();
        check (close (value ("b1_gain"), 1.5f), "a band that has gone isn't changed");
    }
    else check (false, "a field over the first band's pill");
    w.undo();

   #if JUCE_MAC     // (there a menu opens a message later, and not at all when the window has gone by then)
    st::ValueEntry::closeAny();
    test::setBand (w.p, 0, "used", 1);
    w.e().selectBand (1);
    w.run();
    for (const auto& c : cases)
    {
        context.asked.clear();
        const auto before = values (w.p);
        const auto at = c.at();
        w.drag (at, { 30.0f, 30.0f }, juce::ModifierKeys::rightButtonModifier, 2);
        check (context.asked == c.id && changed (before, values (w.p)) == 0, juce::String (c.name) + ": a right-click opens its menu and moves nothing");
        w.e().selectBand (1);
        w.run();
    }
    context.asked.clear();
    w.drag ({ x (450.0f), 300.0f }, { 30.0f, 30.0f }, juce::ModifierKeys::rightButtonModifier, 2);
    check (context.asked.isEmpty() && w.d().getSelectedBand() == 1, "a band has its own menu");
   #endif
    w.ed->setHostContext (nullptr);
    w.ed.reset();
});

static test::Suite adding ("display add and remove", []
{
    Window w;
    Host host (w.p);
    check (! w.d().getPlusBounds().isEmpty(), "an empty window shows the +");
    w.click (w.d().getPlusBounds().getCentre());
    check (w.p.isBandUsed (0) && w.d().getSelectedBand() == 0, "a click on it adds a band and selects it");
    check (w.undo() && ! w.p.isBandUsed (0) && w.d().getSelectedBand() == -1, "one undo step; nothing stays selected");

    w.doubleClick ({ x (200.0f), 330.0f });
    check (w.p.isBandUsed (0) && ! w.p.isBandUsed (1) && closeHz (std::sqrt (w.band (0).lowHz * w.band (0).highHz), 200.0f) && w.d().getSelectedBand() == 0, "double-click on empty space adds one there");

    w.hover ({ x (5000.0f), w.d().getLineY (x (5000.0f)) });
    check (w.d().getPlusBounds().contains (Spot (x (5000.0f), w.d().getLineY (x (5000.0f)))), "the + follows the pointer along the line");
    w.doubleClick (w.d().getPlusBounds().getCentre());
    check (w.p.isBandUsed (1) && ! w.p.isBandUsed (2) && st::testing::openField (w.d()) == nullptr && closeHz (std::sqrt (w.band (1).lowHz * w.band (1).highHz), 5000.0f), "a double click on the + adds one band only");

    check (w.key (juce::KeyPress::deleteKey) && ! w.p.isBandUsed (1) && w.d().getSelectedBand() == -1, "Delete removes the selected band");
    check (w.undo() && w.p.isBandUsed (1), "one undo step");
    w.click (w.d().getPillBounds (0).getCentre());
    check (w.key (juce::KeyPress::backspaceKey) && ! w.p.isBandUsed (0), "Backspace too");
    check (host.clean(), "host gestures are balanced");

    Window full ([] (StMbProcessor& p) { for (int b = 0; b < kMaxBands; ++b) put (p, b, 20.0f * std::exp2 ((float) b), 20.0f * std::exp2 ((float) b + 0.8f)); });
    check (full.d().getPlusBounds().isEmpty(), "no + when all eight bands are in use");
    full.doubleClick ({ x (12000.0f), 330.0f });
    check (BandActions (full.p).getOrder().size() == kMaxBands, "and double-click adds none");
});

static test::Suite menus ("display band menu", []
{
    Window w (test::designState);
    auto item = [&w] (int b, const char* name, float hz = 500.0f) { const bool ok = runItem (w.d().createBandMenu (b, hz), name); w.run(); return ok; };
    check (item (1, "Solo") && w.band (1).solo && item (1, "Solo") && ! w.band (1).solo, "Solo on and off");
    check (item (1, "Mute") && w.band (1).mute && w.undo() && ! w.band (1).mute, "Mute, one undo step");
    check (item (1, "Bypass") && w.band (1).bypass && item (1, "Bypass"), "Bypass");
    check (item (1, getModeNames()[2].toRawUTF8()) && w.band (1).mode == 2, "Mode");
    w.undo();
    check (item (1, "Split here") && BandActions (w.p).joinedAbove (1) == 4 && closeHz (w.band (1).highHz, 500.0f) && w.d().getSelectedBand() == 4, "Split here: the new band is selected");
    check (item (1, "Pull apart from next") && BandActions (w.p).joinedAbove (1) == -1, "Pull apart");
    check (item (1, "Join with next") && BandActions (w.p).joinedAbove (1) == 4, "Join");
    check (item (4, "Remove") && ! w.p.isBandUsed (4) && w.d().getSelectedBand() == -1, "Remove");
    check (! item (1, "Split here", 15000.0f), "no split outside of the band");
    check (! item (3, "Join with next"), "nothing to join above the last band");
    auto menu = w.d().createBandMenu (1, 500.0f);
    w.ed.reset();
    check (runItem (menu, "Solo") && ! w.band (1).solo, "a menu that outlives the window does nothing");
});

static test::Suite listening ("display listening range and meter", []
{
    Window w ([] (StMbProcessor& p)
    {
        test::designState (p);
        test::setBand (p, 1, "sc_source", (float) Source::custom);
        test::setBand (p, 1, "sc_low", 500.0f);
        test::setBand (p, 1, "sc_high", 2000.0f);
    });
    Host host (w.p);
    w.click (w.d().getPillBounds (0).getCentre());
    check (w.d().getListenBounds().isEmpty(), "no bar for a band that listens to itself");
    w.click (w.d().getPillBounds (1).getCentre());
    const auto bar = w.d().getListenBounds();
    check (close (bar.getX(), x (500.0f), 0.6f) && close (bar.getRight(), x (2000.0f), 0.6f), "the bar shows the range");
    w.drag ({ bar.getX(), bar.getCentreY() }, { -50.0f, 0.0f });
    check (w.band (1).scLowHz < 400.0f && closeHz (w.band (1).scHighHz, 2000.0f), "its low end");
    w.undo();
    w.drag ({ bar.getRight(), bar.getCentreY() }, { 60.0f, 0.0f });
    check (w.band (1).scHighHz > 2700.0f && closeHz (w.band (1).scLowHz, 500.0f), "its high end");
    w.undo();
    w.drag (bar.getCentre(), { 70.0f, 0.0f });
    check (w.band (1).scLowHz > 700.0f && close (std::log2 (w.band (1).scHighHz / w.band (1).scLowHz), 2.0f, 0.01f), "or all of it, keeping its width");
    check (w.undo() && closeHz (w.band (1).scLowHz, 500.0f) && closeHz (w.band (1).scHighHz, 2000.0f), "one undo step");
    w.drag ({ bar.getX(), bar.getCentreY() }, { 900.0f, 0.0f });
    check (w.band (1).scLowHz * limits::minWidth <= w.band (1).scHighHz * 1.002f, "its ends never cross");
    check (host.clean(), "host gestures are balanced");
    const auto before = values (w.p);
    w.click (w.d().getMeterBounds().getCentre());
    check (changed (before, values (w.p)) == 0 && w.d().getSelectedBand() == 1, "a click on the meter changes no setting");
});

static test::Suite calm ("display at rest", []
{
    // a cached component that only paints again when it has been repainted
    struct Watch : juce::CachedComponentImage
    {
        explicit Watch (juce::Component& comp) : c (comp) {}
        void paint (juce::Graphics& g) override { c.paintEntireComponent (g, true); }
        bool invalidateAll() override { ++all; return true; }
        bool invalidate (const juce::Rectangle<int>& r) override { (r.getX() >= (int) BandRaster::right ? meter : picture)++; return true; }
        void releaseResources() override {}
        juce::Component& c;
        int all = 0, meter = 0, picture = 0;
    };
    Window w (test::designState);
    test::runMusic (w.p, 40);
    w.run (900);       // sound has stopped: everything comes to rest
    auto* watch = new Watch (w.d());
    w.d().setCachedComponentImage (watch);
    watch->all = 0;       // putting it in counts as a repaint
    w.run (120);
    check (watch->all + watch->picture + watch->meter == 0, "nothing is painted while nothing moves (" + juce::String (watch->all) + ", " + juce::String (watch->picture) + ", " + juce::String (watch->meter) + ")");
    test::setBand (w.p, 0, "gain", 6.0f);
    w.run (5);
    check (watch->picture > 0 && watch->meter == 0, "a change paints the picture, not the meter");
    w.run (200);
    watch->picture = watch->all = 0;
    w.run (60);
    check (watch->picture + watch->all == 0, "and comes to rest again");
});

static test::Suite rough ("display in any state", []
{
    // random values from the host while somebody drags around: no crash, nothing odd in the picture's numbers
    Window w (test::designState);
    Host host (w.p);
    juce::Random r (3);
    juce::Image im (juce::Image::ARGB, 1040, 607, true);
    bool finite = true;
    for (int i = 0; i < 500; ++i)
    {
        const Spot at (r.nextFloat() * 1040.0f, 40.0f + r.nextFloat() * 400.0f);
        if (i % 3 == 0)
            for (int k = 0; k < 4; ++k)
                test::setBand (w.p, r.nextInt (kMaxBands), ids::bandSuffixes[r.nextInt ({ 0, 6 })], 20.0f * std::exp2 (r.nextFloat() * 9.9f));
        if (i % 5 == 0) test::setBand (w.p, r.nextInt (kMaxBands), "gain", 48.0f * r.nextFloat() - 24.0f);
        if (i % 11 == 0) w.d().keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
        const int mods = i % 7 == 0 ? shift : i % 13 == 0 ? alt : 0;
        w.d().mouseMove (st::testing::mouseEvent (w.d(), at, 1, mods));
        w.d().mouseDown (st::testing::mouseEvent (w.d(), at, 1, mods));
        for (int k = 0; k < 4; ++k)
        {
            w.d().mouseDrag (st::testing::mouseEvent (w.d(), at + Spot (r.nextFloat() * 80.0f - 40.0f, r.nextFloat() * 80.0f - 40.0f), 1, mods));
            test::runMusic (w.p, 1);
            w.run (1);
        }
        if (i % 17 != 0) w.d().mouseUp (st::testing::mouseEvent (w.d(), at, 1, mods));
        if (i % 10 == 0) { juce::Graphics g (im); w.d().paint (g); }
        for (float px = 0.0f; px < 980.0f; px += 70.0f) finite = finite && std::isfinite (w.d().getLineY (px));
    }
    check (finite, "the line has a place everywhere");
    w.ed.reset();
    check (host.open.empty(), "closing the window in the middle of a drag ends the host's gesture");
});

/** The wheel as it comes from the system: a band stays in hand while its handles move and the mouse rests. */
static test::Suite resting ("display wheel under a resting mouse", []
{
    Window w (test::designState);
    w.ed->setVisible (true);
    w.ed->addToDesktop (juce::ComponentPeer::windowIsTemporary);
    st::pumpMessages (0.06);
    w.run();
    auto only = [&] (const std::vector<float>& before, int band)
    {
        const auto after = values (w.p);
        const int i = w.p.param (ids::band (band, "range")).getParameterIndex();
        return changed (before, after) == 1 && std::abs (after[(size_t) i] - before[(size_t) i]) > 1.0e-5f;
    };
    for (const int mods : { 0, shift })
        for (const int b : { 1, 2, 1 })
        {
            const float way = mods == 0 ? 12.0f : 3.0f;
            test::setBand (w.p, b, "range", 4.0f);
            w.run();
            const auto before = values (w.p);
            st::testing::turnWheel (w.d(), w.d().getPillBounds (b).getCentre(), 60, [&w] { st::pumpMessages (0.005); w.run (2); }, mods);
            check (close (w.band (b).rangeDb, 4.0f + way, 0.03f) && only (before, b), "60 notches on the pill of band " + juce::String (b + 1) + ": " + juce::String (w.band (b).rangeDb - 4.0f, 2) + " dB, all its own");
        }

    // the band goes while the wheel turns it
    const auto pill = w.d().getPillBounds (1).getCentre();
    st::testing::turnWheel (w.d(), pill, 1, [&w] { st::pumpMessages (0.005); w.run (1); }, 0);
    test::setBand (w.p, 1, "used", 0);
    const float range = w.band (1).rangeDb;
    st::testing::turnWheel (w.d(), pill, 5, [&w] { st::pumpMessages (0.005); w.run (1); }, 0);
    check (juce::exactlyEqual (w.band (1).rangeDb, range), "a band that has gone isn't turned");
    w.ed->removeFromDesktop();
});

static test::Suite untouched ("text fields left as they are", []
{
    Window w (test::designState);
    w.e().selectBand (1);
    w.run();
    const int tried = st::testing::checkUntouchedFields (*w.ed, check);
    check (tried == 12, juce::String (tried) + " values have a text field");
});

static test::Suite closing ("display and panel closed while held", []
{
    struct Gestures : juce::AudioProcessorParameter::Listener
    {
        int open = 0;
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool begins) override { open += begins ? 1 : -1; }
    };
    for (const juce::String what : { "pill", "threshold", "edge", "release", "delta" })
    {
        Window w (test::designState);
        w.e().selectBand (1);
        w.run();
        Gestures g;
        for (auto* q : w.p.getParameters()) q->addListener (&g);
        juce::Component* c = &w.d();
        Spot at = w.d().getPillBounds (1).getCentre();
        if (what == "edge") at = w.d().getJointBounds (1).isEmpty() ? w.d().getGripBounds (1, true).getCentre() : w.d().getJointBounds (1).getCentre();
        if (what == "release") { c = w.e().getPanel().getKnob ("release"); at = c->getLocalBounds().toFloat().getCentre(); }
        if (what == "delta")   { c = w.e().getFooter().getControls()[7]; at = c->getLocalBounds().toFloat().getCentre(); }
        const int mods = what == "threshold" ? alt : 0;
        c->mouseDown (st::testing::mouseEvent (*c, at, 1, mods));
        c->mouseDrag (st::testing::mouseEvent (*c, at.translated (12.0f, 12.0f), 1, mods));
        const int held = g.open;
        w.ed.reset();
        check (held > 0 && g.open == 0, what + ": " + juce::String (held) + " gestures while held, " + juce::String (g.open) + " after the window has closed");
        check (w.p.apvts.getRawParameterValue (ids::delta)->load() < 0.5f, what + ": nothing is left listening");
        for (auto* q : w.p.getParameters()) q->removeListener (&g);
    }

    // and every knob, number and switch of the panel and the footer (a menu would open)
    int tried = 0;
    for (int which = 0; which <= tried; ++which)
    {
        Window w (test::designState);
        w.e().selectBand (1);
        w.run();
        juce::Array<st::ParameterControl*> all;
        std::function<void (juce::Component&)> collect = [&] (juce::Component& in)
        {
            if (auto* c = dynamic_cast<st::ParameterControl*> (&in); c != nullptr && dynamic_cast<st::Dropdown*> (&in) == nullptr) all.add (c);
            for (auto* child : in.getChildren()) collect (*child);
        };
        collect (w.e().getPanel());
        collect (w.e().getFooter());
        if (which >= all.size()) break;
        tried = all.size();
        Gestures g;
        for (auto* q : w.p.getParameters()) q->addListener (&g);
        auto& c = *all[which];
        const auto name = c.getParameter().getName (64);
        const auto at = c.getLocalBounds().toFloat().getCentre();
        c.mouseDown (st::testing::mouseEvent (c, at));
        c.mouseDrag (st::testing::mouseEvent (c, at.translated (3.0f, -12.0f)));
        w.ed.reset();
        check (g.open == 0, name + ": " + juce::String (g.open) + " gestures open after the window has closed");
        for (auto* q : w.p.getParameters()) q->removeListener (&g);
    }
    check (tried >= 15, juce::String (tried) + " controls tried");
});
