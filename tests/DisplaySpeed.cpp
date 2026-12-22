// How long the display takes per frame at 2x, while sound plays.
#include "Harness.h"
#include "DisplayStill.h"

namespace
{
    struct Timing
    {
        std::vector<double> ms;
        void add (double t) { ms.push_back (t); }
        double average() const { double s = 0.0; for (auto v : ms) s += v; return s / (double) ms.size(); }
        double worst() const { return *std::max_element (ms.begin(), ms.end()); }
        double part (int percent) const { auto v = ms; std::sort (v.begin(), v.end()); return v[v.size() * (size_t) percent / 100]; }
        juce::String text() const { return juce::String (average(), 2) + " ms, half of them below " + juce::String (part (50), 2) + ", 99 % " + juce::String (part (99), 2) + ", worst " + juce::String (worst(), 2); }
    };
    double now() { return juce::Time::getMillisecondCounterHiRes(); }

    struct Result { Timing tick, paint, all, scene; };
    Result measure (const std::function<void (StMbProcessor&)>& setup, const std::function<void (StMbProcessor&, int frame)>& every = {})
    {
        StMbProcessor p;
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        setup (p);
        p.applyPendingChanges();
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto& e = dynamic_cast<StMbEditor&> (*ed);
        e.setSize (StMbEditor::designWidth, StMbEditor::designHeight);
        e.driveFramesManually();
        auto& d = e.getDisplay();
        juce::Image im (juce::Image::ARGB, 2 * d.getWidth(), 2 * d.getHeight(), true);
        juce::Image reduced (juce::Image::ARGB, 200, 60, true, juce::SoftwareImageType());
        Result r;
        for (int i = -20; i < 300; ++i)
        {
            test::runMusic (p, 2);
            if (every) every (p, i);
            const double t0 = now();
            d.tick (1.0 / 60.0);
            const double t1 = now();
            {
                juce::Graphics g (im);
                g.addTransform (juce::AffineTransform::scale (2.0f));
                d.paint (g);
            }
            const double t2 = now();
            {
                juce::Graphics g (reduced);
                g.addTransform (juce::AffineTransform::translation (-120.0f, -460.0f).scaled (0.25f));
                d.paintScene (g);
            }
            const double t3 = now();
            if (i < 0) continue;
            r.tick.add (t1 - t0);
            r.paint.add (t2 - t1);
            r.all.add (t2 - t0);
            r.scene.add (t3 - t2);
        }
        return r;
    }

    /** Other work on this computer (or the computer dozing off) must not fail the test: the best of up to three goes counts. */
    void report (const char* what, const std::function<Result()>& go, double budget)
    {
        budget *= st::paintTimeSlack();
        auto r = go();
        for (int again = 0; again < 2 && r.all.part (50) >= budget; ++again)
        {
            const auto next = go();
            if (next.all.part (50) < r.all.part (50)) r = next;
        }
        std::cout << "  " << what << ": frame " << r.all.text() << "\n      (tick " << r.tick.text() << "; paint " << r.paint.text() << "; behind glass " << r.scene.text() << ")" << std::endl;
        test::check (r.all.part (50) < budget, juce::String (what) + ": a frame stays under " + juce::String (budget, 1) + " ms");
    }
}

static test::Suite speed ("display paint time", []
{
    report ("design", [] { return measure (test::designState); }, 5.0);
    auto eight = [] (StMbProcessor& p)
    {
        const float edges[] = { 20, 60, 130, 300, 800, 1800, 4200, 9000, 20000 };
        for (int b = 0; b < 8; ++b)
        {
            test::setBand (p, b, "used", 1);
            test::setBand (p, b, "low", edges[b]);
            test::setBand (p, b, "high", edges[b + 1]);
            test::setBand (p, b, "range", 24);
            test::setBand (p, b, "gain", (float) ((b * 7) % 13) - 6.0f);
        }
    };
    report ("eight bands", [&] { return measure (eight); }, 5.0);
    report ("eight bands, one dragged", [&] { return measure (eight, [] (StMbProcessor& p, int i)
    {
        const float hz = 800.0f * std::exp2 (0.4f * (float) std::sin (i * 0.1));
        test::setBand (p, 3, "high", hz);
        test::setBand (p, 4, "low", hz);
        test::setBand (p, 4, "gain", 6.0f * (float) std::sin (i * 0.07));
    }); }, 5.0);
});
