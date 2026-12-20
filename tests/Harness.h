#pragma once
#include <PluginProcessor.h>
#include <PluginEditor.h>
#include <st_shell/testing/st_test_app.h>
#include <iostream>

// Suites and snapshot jobs register themselves from any tests/*.cpp:
//   static test::Suite s ("engine flat", [] { test::check (ok, "what"); });
//   static test::Shot  t ("01_design", [] (StMbProcessor& p) { test::designState (p); });
// StMbPluginTests                       runs every suite
//   --list                              prints suite names
//   --only <text>[,<text>...]           suites whose name contains a text
//   --snapshot <dir> [--shot <text>]    renders the editor states to PNG (2x)
namespace test
{
void check (bool ok, const juce::String& what);       // prints failures, counts both
struct Suite { Suite (const char* name, std::function<void()> run); };
struct Shot
{
    /** setup: before the window opens. afterOpen: a moment later, with the window. scale: of the window. */
    Shot (const char* name, std::function<void (StMbProcessor&)> setup, std::function<void (StMbEditor&)> afterOpen = {}, float scale = 1.0f, int ticks = 60);
};

void set (StMbProcessor&, const juce::String& id, float plainValue);
void setBand (StMbProcessor&, int band, const juce::String& suffix, float plainValue);
/** The four bands of the approved design (slot 2 = cyan selected). */
void designState (StMbProcessor&);
/** Processes `blocks` blocks of music-like test sound (continues between calls). */
void runMusic (StMbProcessor&, int blocks, int blockSize = 512);
}
