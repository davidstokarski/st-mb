// The display draws only what has changed since the frame before. Here that is compared with the same drawn anew.
#include "Harness.h"
#include "PlainRaster.h"
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_pictures.h>

using namespace stmb;
using test::check;

namespace
{
    struct Difference
    {
        int most = 0, count = 0;
        juce::Point<int> where;
        void add (const Difference& d) { count += d.count; if (d.most > most) { most = d.most; where = d.where; } }
        juce::String text() const { return " (" + juce::String (count) + " values differ, at most by " + juce::String (most) + " at " + where.toString() + ")"; }
    };

    /** The largest difference of a channel, and how many are further apart than `allowed`. */
    Difference compare (const juce::Image& x, const juce::Image& y, int allowed, juce::Range<int> notIn = {})
    {
        const juce::Image::BitmapData a (x, juce::Image::BitmapData::readOnly), b (y, juce::Image::BitmapData::readOnly);
        Difference d;
        for (int row = 0; row < a.height; ++row)
        {
            if (notIn.contains (row)) continue;
            const auto *p = a.getLinePointer (row), *q = b.getLinePointer (row);
            for (int i = 0; i < a.width * a.pixelStride; ++i)
            {
                const int diff = std::abs ((int) p[i] - (int) q[i]);
                if (diff > allowed) ++d.count;
                if (diff > d.most) { d.most = diff; d.where = { i / a.pixelStride, row }; }
            }
        }
        return d;
    }

    /** Pictures that change like the display's: sometimes only the sound moves, sometimes a band. */
    struct Scenes
    {
        explicit Scenes (int seed) : rng (seed) { colours(); curves (true); marks(); levels(); }
        float some (float from, float to) { return from + (to - from) * rng.nextFloat(); }

        void levels()
        {
            // soft hills with steep peaks; now and then silence, or more than fits
            const float loud = rng.nextInt (9) == 0 ? 520.0f : rng.nextInt (9) == 0 ? 30.0f : some (120.0f, 420.0f);
            float at[5], width[5], tall[5];
            for (int k = 0; k < 5; ++k) { at[k] = some (0.0f, 988.0f); width[k] = some (6.0f, 90.0f); tall[k] = some (0.0f, 260.0f); }
            const float turn = some (0.004f, 0.03f), lift = some (-30.0f, 40.0f);
            for (size_t x = 0; x < s.post.size(); ++x)
            {
                float y = loud + 25.0f * std::sin ((float) x * turn);
                for (int k = 0; k < 5; ++k) y -= tall[k] * std::exp (-juce::square (((float) x - at[k]) / width[k]));
                s.pre[x] = juce::jlimit (37.0f, 515.8f, y);
                s.post[x] = juce::jlimit (37.0f, 515.8f, y + lift * std::sin ((float) x * 0.011f));
            }
        }
        void curves (bool gainToo)
        {
            const float a = some (-60.0f, 60.0f), b = some (0.0f, 90.0f), turn = some (0.004f, 0.02f), open = rng.nextInt (4) == 0 ? 0.0f : 1.0f;
            for (size_t x = 0; x < s.gain.size(); ++x)
            {
                if (gainToo) s.gain[x] = 145.8f + a * std::tanh (4.0f * std::sin ((float) x * turn));
                s.change[x] = s.gain[x] + open * b * juce::jmax (0.0f, std::sin ((float) x * 0.013f + b));
            }
        }
        void colours()
        {
            float edge[4], r[5], g[5], b[5], a[5];
            for (int k = 0; k < 5; ++k) { r[k] = some (0.0f, 1.0f); g[k] = some (0.0f, 1.0f); b[k] = some (0.0f, 1.0f); a[k] = some (0.2f, 1.0f); }
            for (int k = 0; k < 4; ++k) edge[k] = 988.0f * ((float) k + some (0.2f, 1.0f)) / 5.0f;
            for (size_t x = 0; x < s.gain.size(); ++x)
            {
                size_t k = 0;
                while (k < 4 && (float) x > edge[k]) ++k;
                for (auto* ink : { &s.fill, &s.line, &s.gainLine, &s.zone }) { ink->r[x] = r[k]; ink->g[x] = g[k]; ink->b[x] = b[k]; ink->a[x] = a[k]; }
                s.fill.a[x] *= 0.5f;
                s.select[x] = k == 2 ? 1.0f : 0.1f * (float) k;
            }
        }
        void marks()
        {
            s.dots.clear();
            s.edges.clear();
            for (int k = rng.nextInt (6); k > 0; --k) s.edges.push_back ({ some (-2.0f, 990.0f), some (0.1f, 1.6f) });
            const float y = some (90.0f, 300.0f);
            for (float x = some (0.0f, 400.0f); x < 900.0f; x += 4.8f) s.dots.push_back ({ x, y + 20.0f * std::sin (x * 0.02f), 0.8f, 0.6f, 0.5f, 0xff40c0d0u });
        }

        BandRaster::Scene s;
        juce::Random rng;
    };

    /** The display's part of a window with some room around it, `scale` pixels to a px. */
    struct Stage : juce::Component
    {
        Stage() { addAndMakeVisible (display); setSize (1040, 660); }
        template <typename Paint>
        juce::Image picture (float scale, Paint&& paint)
        {
            juce::Image im (juce::Image::ARGB, (int) std::ceil (1040.0f * scale), (int) std::ceil (660.0f * scale), true);
            juce::Graphics g (im);
            g.addTransform (juce::AffineTransform::scale (scale));
            g.addTransform (juce::AffineTransform::translation (getLocalPoint (&display, juce::Point<float>())));
            paint (g);
            return im;
        }
        juce::Component display;
    };
}

static test::Suite raster ("display picture", []
{
    // whole pixels, a window between two pixel sizes, and a scale at which the picture is stretched
    for (const auto& [scale, name] : { std::pair { 1.0f, "1x" }, { 1.5f, "1.5x" }, { 2.0f, "2x" }, { 1.3f, "1.3x" }, { 2.4f, "2.4x" } })
    {
        Stage stage;
        stage.display.setBounds (0, 43, 1040, 607);
        Scenes scenes (91);
        auto& rng = scenes.rng;
        BandRaster quick;
        plain::BandRaster slow;
        Difference worst, still, soft;
        juce::Image before;
        for (int round = 0; round < 60; ++round)
        {
            int what = 0;
            if (round > 0)
            {
                if (rng.nextInt (4) != 0) { what |= BandRaster::levels; scenes.levels(); }
                if (rng.nextInt (3) == 0) { what |= BandRaster::liveChange; scenes.curves (false); }
                if (rng.nextInt (5) == 0)
                {
                    what = BandRaster::everything;
                    if (rng.nextBool()) scenes.colours();
                    if (rng.nextBool()) scenes.curves (true);
                    if (rng.nextBool()) scenes.marks();
                    if (rng.nextInt (3) == 0) scenes.s.spectrum = rng.nextInt (3) == 0 ? 0.0f : scenes.some (0.0f, 1.0f);
                    if (rng.nextInt (3) == 0) scenes.s.preLine = rng.nextInt (3) == 0 ? 0.0f : scenes.some (0.0f, 1.0f);
                }
            }
            quick.scene = scenes.s;
            const auto rows = quick.update (what);
            if (rng.nextInt (5) == 0) continue;           // a frame the system leaves out
            const auto a = stage.picture (scale, [&] (juce::Graphics& g) { quick.draw (g, stage.display); });
            slow.scene = scenes.s;
            slow.markDirty();
            const auto b = stage.picture (scale, [&] (juce::Graphics& g) { slow.draw (g, stage.display); });
            worst.add (compare (a, b, 1));

            // only these rows are repainted: nothing may have changed in the others
            if (before.isValid())
                still.add (compare (a, before, 0, { (int) std::floor (scale * (43.0f + rows.getStart())), (int) std::ceil (scale * (43.0f + rows.getEnd())) }));
            before = a;

            if (round % 6 == 0)
            {
                auto part = [&] (auto& r)
                {
                    juce::Image im (juce::Image::ARGB, 200, 60, true, juce::SoftwareImageType());
                    juce::Graphics g (im);
                    g.addTransform (juce::AffineTransform::translation (-120.0f, -420.0f).scaled (0.25f));
                    r.drawSoft (g, stage.display);
                    return im;
                };
                // (the plain one would draw itself anew for this small picture)
                const auto quickly = part (quick);
                if (scale <= 1.0f) soft.add (compare (quickly, part (slow), 1));
            }
        }
        const juce::String at (name);
        check (worst.count == 0, "looks like the plain one at " + at + worst.text());
        check (still.count == 0, "nothing changes outside of the rows it reports at " + at + still.text());
        check (soft.count == 0, "nor behind glass at " + at + soft.text());
    }
});

static test::Suite kept ("display kept pictures", []
{
    // The window after some frames of music and whatever somebody does to it, against the same window drawn anew: painting it
    // at another scale in between throws every kept picture away.
    StMbProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    test::designState (p);
    p.applyPendingChanges();
    const auto before = p.apvts.copyState();
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto& e = dynamic_cast<StMbEditor&> (*ed);
    e.setSize (StMbEditor::designWidth, StMbEditor::designHeight);
    e.driveFramesManually();
    auto& d = e.getDisplay();

    auto paint = [&e] (float scale)
    {
        juce::Image im (juce::Image::ARGB, (int) std::ceil (scale * (float) e.getWidth()), (int) std::ceil (scale * (float) e.getHeight()), true);
        juce::Graphics g (im);
        g.addTransform (juce::AffineTransform::scale (scale));
        e.paintEntireComponent (g, true);
        return im;
    };
    Difference playing, resting;
    juce::String worstPlaying, worstResting;
    auto look = [&] (Difference& sum, juce::String& worst, const juce::String& what)
    {
        for (const float scale : { 2.0f, 1.5f })
        {
            for (int i = 0; i < 3; ++i) paint (scale);       // (a picture is made when something has stood still)
            const auto now = paint (scale);
            paint (1.0f);
            const auto anew = paint (scale);
            const auto diff = compare (now, anew, 2);
            if (diff.most > sum.most) worst = what + " at " + juce::String (scale, 1) + "x";
            if (diff.count > 0) st::testing::saveDifference (now, anew, diff.where, what);
            if (! st::testing::onlyRounding (diff.count, now, anew)) sum.add (diff);
        }
    };
    auto run = [&] (int frames, bool music)
    {
        for (int i = 0; i < frames; ++i)
        {
            if (music) test::runMusic (p, 1);
            e.stepFrame (1.0 / 60.0);
            paint (2.0f);
        }
    };
    auto step = [&] (const juce::String& what, const std::function<void()>& change)
    {
        for (int i = 0; i < 3; ++i) paint (2.0f);                   // pictures of how it was: these must not survive
        change();
        run (5, true);
        st::pumpMessages (0.05);                                    // the controls hear of a new value by message
        e.stepFrame (0.06);                                         // (time for the glass to catch up with what is behind it)
        look (playing, worstPlaying, what);
        run (20, true);
        for (int i = 0; i < 260; ++i) e.stepFrame (1.0 / 60.0);     // the sound has stopped, the held peak falls
        run (20, false);
        look (resting, worstResting, what);
    };
    auto pointer = [&d] (float x, float y) { d.mouseMove (st::testing::mouseEvent (d, { x, y })); };

    step ("four bands", [] {});
    step ("a band selected", [&] { e.selectBand (1); });
    step ("its gain", [&] { test::setBand (p, 1, "gain", 7.0f); });
    step ("its threshold", [&] { test::setBand (p, 1, "threshold", -41.0f); });
    auto* dial = e.getPanel().getDial();
    const auto onDial = st::testing::mouseEvent (*dial, dial->getLocalBounds().getCentre().toFloat());
    step ("the dial held", [&] { dial->mouseDown (onDial); });
    step ("and let go", [&] { dial->mouseUp (onDial); });
    step ("typing a threshold", [&] { dial->showTextEntry(); });
    step ("and done", [&] { if (auto* field = st::testing::openField (*dial)) field->onReturnKey(); });
    step ("its range and mode", [&] { test::setBand (p, 1, "range", 20.0f); test::setBand (p, 1, "mode", 2.0f); });
    step ("another band", [&] { e.selectBand (2); });
    step ("a band moved", [&] { test::setBand (p, 0, "low", 30.0f); test::setBand (p, 0, "high", 70.0f); });
    step ("solo and mute", [&] { test::setBand (p, 1, "solo", 1.0f); test::setBand (p, 3, "mute", 1.0f); });
    step ("the pointer over a pill", [&] { const auto c = d.getPillBounds (2).getCentre(); pointer (c.x, c.y); });
    step ("over an edge", [&] { pointer (BandDisplay::xForHz (p.getBandSettings (1).lowHz), 300.0f); });
    step ("a drag", [&] { st::testing::click (d, d.getPillBounds (0).getCentre()); });
    step ("the analyser: only before", [&] { e.setAnalyzerMode (2); });
    step ("no analyser", [&] { e.setAnalyzerMode (0); });
    step ("both", [&] { e.setAnalyzerMode (3); });
    step ("a smaller window", [&] { e.setSize (StMbEditor::designWidth * 3 / 4, StMbEditor::designHeight * 3 / 4); });
    step ("the panel closed", [&] { e.selectBand (-1); });
    step ("a preset", [&] { p.presets.loadPreset (4); });
    step ("full size again", [&] { e.setSize (StMbEditor::designWidth, StMbEditor::designHeight); e.selectBand (0); });
    step ("a removed band", [&] { test::setBand (p, 0, "used", 0.0f); });

    check (playing.count == 0, "while music plays, kept and new pictures are the same" + playing.text() + ", " + worstPlaying);
    check (resting.count == 0, "at rest the whole window too" + resting.text() + ", " + worstResting);
    ed.reset();
    p.apvts.replaceState (before);
});
