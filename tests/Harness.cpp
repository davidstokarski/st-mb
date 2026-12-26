#include "Harness.h"
#include <st_shell/testing/st_load.h>
#if JUCE_MAC
 #include <filesystem>
 #include <unistd.h>
#endif

namespace test
{
namespace
{
    struct S { juce::String name; std::function<void()> run; };
    struct J { juce::String name; std::function<void (StMbProcessor&)> setup; std::function<void (StMbEditor&)> afterOpen; float scale; int ticks; MakeView make; };
    std::vector<S>& suites() { static std::vector<S> v; return v; }
    std::vector<J>& shots()  { static std::vector<J> v; return v; }
    int passed = 0, failed = 0, skips = 0;
    juce::File shotDir;
    juce::String shotFilter;
}

void check (bool ok, const juce::String& what)
{
    if (ok) { ++passed; return; }
    ++failed;
    std::cout << "  FAILED: " << what << std::endl;
}

void skipped (const juce::String& what)
{
    ++skips;
    std::cout << "  SKIPPED (needs the real engine): " << what << std::endl;
}

bool homeIsScratch()
{
   #if JUCE_MAC
    return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFileName().startsWith ("st-mb-tests-");
   #else
    return juce::SystemStats::getEnvironmentVariable ("CI", {}).isNotEmpty();   // a throw-away machine
   #endif
}

bool engineIsPlaceholder()
{
    // far above the threshold every real compressor turns down
    stmb::BandSettings b;
    b.used = true;  b.thresholdDb = -40.0f;  b.ratio = 4.0f;  b.rangeDb = 12.0f;
    return std::abs (stmb::Engine::staticGainDb (0.0f, b)) < 0.01f;
}

Suite::Suite (const char* name, std::function<void()> run) { suites().push_back ({ name, std::move (run) }); }
Shot::Shot (const char* name, std::function<void (StMbProcessor&)> setup, std::function<void (StMbEditor&)> afterOpen, float scale, int ticks)
{
    shots().push_back ({ name, std::move (setup), std::move (afterOpen), scale, ticks, {} });
}
ViewShot::ViewShot (const char* name, std::function<void (StMbProcessor&)> setup, MakeView make, int ticks)
{
    shots().push_back ({ name, std::move (setup), {}, 1.0f, ticks, std::move (make) });
}

void set (StMbProcessor& p, const juce::String& id, float v) { auto& prm = p.param (id); prm.setValueNotifyingHost (prm.convertTo0to1 (v)); }
void setBand (StMbProcessor& p, int b, const juce::String& suffix, float v) { set (p, stmb::ids::band (b, suffix), v); }

void designState (StMbProcessor& p)
{
    struct B { float lo, hi, thr, range, ratio, knee, gain, attack, release; };
    const B bands[] = { { 32, 110, -20, 8, 3, 6, 1.5f, 25, 160 }, { 200, 1200, -24, 10, 3.5f, 8, 2, 12, 140 },
                        { 2400, 6000, -28, 12, 5, 4, 0, 2, 60 },  { 6000, 16000, -31, 6, 2, 10, 1, 5, 90 } };
    for (int i = 0; i < 4; ++i)
    {
        const auto& b = bands[i];
        setBand (p, i, "used", 1);        setBand (p, i, "low", b.lo);      setBand (p, i, "high", b.hi);
        setBand (p, i, "threshold", b.thr); setBand (p, i, "range", b.range); setBand (p, i, "ratio", b.ratio);
        setBand (p, i, "knee", b.knee);   setBand (p, i, "gain", b.gain);   setBand (p, i, "attack", b.attack);
        setBand (p, i, "release", b.release);
    }
    setBand (p, 1, "lookahead", 1.0f);
    p.uiState.setProperty ("selectedBand", 1, nullptr);
}

void runMusic (StMbProcessor& p, int blocks, int blockSize)
{
    static double t = 0.0;
    static juce::Random rng (7);
    static float pink[4] {};
    const double fs = p.getSampleRateOrDefault();
    juce::AudioBuffer<float> b (juce::jmax (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), blockSize);
    juce::MidiBuffer midi;
    for (int k = 0; k < blocks; ++k)
    {
        for (int i = 0; i < blockSize; ++i, t += 1.0 / fs)
        {
            auto env = [] (double phase, double decay) { return (float) std::exp (-phase / decay); };
            const double beat = std::fmod (t, 0.5), off = std::fmod (t + 0.25, 0.5), eighth = std::fmod (t, 0.125), bar = std::fmod (t, 2.0);
            auto sine = [] (double hz, double time) { return (float) std::sin (juce::MathConstants<double>::twoPi * hz * time); };
            const float white = rng.nextFloat() * 2.0f - 1.0f;
            pink[0] = 0.997f * pink[0] + 0.03f * white;  pink[1] = 0.96f * pink[1] + 0.06f * white;  pink[2] = 0.6f * pink[2] + 0.12f * white;
            const float noise = pink[0] + pink[1] + pink[2];
            const float kick = 0.55f * env (beat, 0.12) * sine (52.0 + 60.0 * std::exp (-beat / 0.02), beat);
            const float bass = 0.22f * sine (bar < 1.0 ? 98.0 : 73.4, t);
            const float chord = 0.07f * (sine (220.0, t) + sine (329.6, t) + sine (440.0, t) + sine (659.3, t) + sine (1108.7, t)) * (0.5f + 0.5f * env (off, 0.2));
            const float snare = 0.35f * env (off, 0.07) * (0.6f * white + 0.5f * sine (190.0, t));
            const float hat = 0.12f * env (eighth, 0.02) * (white - pink[2]);
            const float v = 0.75f * (kick + bass + chord + snare + hat + 0.05f * noise);
            for (int c = 0; c < b.getNumChannels(); ++c) b.setSample (c, i, v * (c == 1 ? 0.94f : 1.0f));
        }
        p.processBlock (b, midi);
    }
}

//==============================================================================
namespace
{
    struct Snapshots : juce::Timer
    {
        std::unique_ptr<StMbProcessor> p;
        std::unique_ptr<juce::Component> ed;
        size_t index = 0;
        int ticks = 0;
        bool opened = false;

        void timerCallback() override
        {
            auto& jobs = shots();
            while (ed == nullptr && index < jobs.size() && shotFilter.isNotEmpty() && ! jobs[index].name.contains (shotFilter)) ++index;
            if (index >= jobs.size()) { stopTimer(); juce::JUCEApplicationBase::quit(); return; }
            auto& j = jobs[index];
            if (ed == nullptr)
            {
                p = std::make_unique<StMbProcessor>();
                p->setPlayConfigDetails (2, 2, 48000.0, 512);
                p->prepareToPlay (48000.0, 512);
                if (j.setup) j.setup (*p);
                p->applyPendingChanges();
                runMusic (*p, 200);
                if (j.make) ed = j.make (*p);
                else
                {
                    ed.reset (p->createEditor());
                    ed->setSize (juce::roundToInt ((float) StMbEditor::designWidth * j.scale), juce::roundToInt ((float) StMbEditor::designHeight * j.scale));
                }
                ticks = 0;
                opened = false;
            }
            runMusic (*p, 2);
            if (! opened && ticks > 6) { if (j.afterOpen) j.afterOpen (dynamic_cast<StMbEditor&> (*ed)); opened = true; }
            if (++ticks > j.ticks)
            {
                auto file = shotDir.getChildFile (j.name + ".png");
                file.deleteFile();
                juce::FileOutputStream out (file);
                juce::PNGImageFormat().writeImageToStream (ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f), out);
                std::cout << "wrote " << file.getFullPathName() << std::endl;
                ed.reset();
                p.reset();
                ++index;
            }
        }
    };

    struct SnapshotApp : juce::JUCEApplicationBase
    {
        std::unique_ptr<Snapshots> s;
        const juce::String getApplicationName() override { return "StMbSnapshots"; }
        const juce::String getApplicationVersion() override { return "1"; }
        bool moreThanOneInstanceAllowed() override { return true; }
        void initialise (const juce::String&) override { shotDir.createDirectory(); s = std::make_unique<Snapshots>(); s->startTimerHz (60); }
        void shutdown() override { s.reset(); }
        void anotherInstanceStarted (const juce::String&) override {}
        void systemRequestedQuit() override { quit(); }
        void suspended() override {}
        void resumed() override {}
        void unhandledException (const std::exception*, const juce::String&, int) override {}
    };
    juce::JUCEApplicationBase* createApp() { return new SnapshotApp(); }

    Shot design ("01_design", designState);
    Shot empty  ("02_empty", {});
}

static int run (int argc, char** argv)
{
    const juce::StringArray args (argv + 1, argc - 1);
    auto value = [&args] (const char* key) { const int i = args.indexOf (key); return i >= 0 && i + 1 < args.size() ? args[i + 1] : juce::String(); };

    if (args.contains ("--list")) { for (auto& s : suites()) std::cout << s.name << "\n"; return 0; }
    if (args.contains ("--snapshot"))
    {
        shotDir = juce::File::getCurrentWorkingDirectory().getChildFile (value ("--snapshot"));
        shotFilter = value ("--shot");
        juce::JUCEApplicationBase::createInstance = &createApp;
        return st::runTestApp (argc, argv);
    }

    juce::ScopedJuceInitialiser_GUI gui;
    if (args.contains ("--load"))       // processor time while it plays, as a DAW's meter shows it (options: st_load.h)
    {
        StMbProcessor p;
        return st::runLoadTool (p, args, { { "panel", [&p] { test::designState (p); p.uiState.setProperty ("selectedBand", 1, nullptr); } } });     // four bands at work, one of them open
    }
    const auto only = juce::StringArray::fromTokens (value ("--only"), ",", "");
    int ran = 0;
    for (auto& s : suites())
    {
        bool wanted = only.isEmpty();
        for (auto& o : only) wanted = wanted || s.name.containsIgnoreCase (o);
        if (! wanted) continue;
        ++ran;
        const int f0 = failed, p0 = passed;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        std::cout << s.name << std::endl;
        s.run();
        std::cout << "  " << (failed == f0 ? "ok" : "FAILED") << " (" << (passed - p0) << " passed, " << (failed - f0) << " failed, "
                  << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 2) << " s)" << std::endl;
    }
    std::cout << (failed == 0 && ran > 0 ? "ALL PASSED" : "FAILED") << " (" << ran << " suites, " << passed << " checks, " << failed << " failures"
              << (skips > 0 ? ", " + juce::String (skips) + " SKIPPED" : juce::String()) << ")" << std::endl;
    return failed == 0 && ran > 0 ? 0 : 1;
}
}

int main (int argc, char** argv)
{
   #if JUCE_MAC
    // Presets and shared settings live in the home folder, and the system does not go by HOME: without this the tests would
    // read (and write) the user's own. Must come before anything asks for the folder.
    const auto home = std::filesystem::temp_directory_path() / ("st-mb-tests-" + std::to_string (getpid()));
    std::filesystem::create_directories (home / "Library");
    setenv ("CFFIXED_USER_HOME", home.c_str(), 1);
    const int result = test::run (argc, argv);
    std::error_code ignored;
    std::filesystem::remove_all (home, ignored);
    return result;
   #else
    return test::run (argc, argv);
   #endif
}
