#pragma once
#include "../PluginProcessor.h"

namespace stmb
{

/** Everything the window does to bands, in one place (display, panel, strip and tests use it). Message thread. Each call is
    one undo step and one host gesture per parameter it changes. Bands never overlap; two bands whose edges are equal are
    joined (dragging that edge moves both). Automation may put bands in any order or over each other: the calls cope with
    that and change only the bands they are asked to change. */
struct BandActions
{
    explicit BandActions (StMbProcessor& p) : proc (p) {}
    StMbProcessor& proc;

    /** A stretch of the spectrum no band covers. */
    struct Gap { float lowHz, highHz; };
    std::vector<Gap> getGaps() const;
    /** Used bands from low to high. */
    std::vector<int> getOrder() const;
    /** The band whose low edge is this band's high edge (and the other way round), or -1. */
    int joinedAbove (int band) const;
    int joinedBelow (int band) const;
    /** Two edges this close count as one (parameters pass through the host as 0..1 and may come back a hair off). */
    static bool sameEdge (float a, float b) noexcept { return std::abs (std::log (a / b)) < 1.0e-3f; }

    /** Adds a band around hz inside the gap there (about two octaves wide, or what fits). Takes the lowest free slot, with
        default values; what it would listen to as a custom range starts as its own range. Returns the slot, or -1 (no slot,
        no room, hz inside a band). */
    int addBand (float hz);
    void removeBand (int band);
    /** Cuts a band in two joined bands at hz; the new one copies its settings and takes the upper part. Returns the new slot
        or -1. */
    int splitBand (int band, float hz);
    /** Pulls two joined bands a little apart / joins neighbours by moving their edges to the middle of the gap. */
    void separate (int lowerBand);
    void join (int lowerBand);

    /** The next band above / below that does not overlap this one (joined or with a gap between), or -1. */
    int neighbourAbove (int band) const;
    int neighbourBelow (int band) const;

    /** An edge of a band, which two joined bands share, and how far it may go: to the neighbour, and no band gets too narrow. */
    struct Edge { int lower = -1, upper = -1; float from = 0.0f, to = 0.0f; };      // lower: the band whose high edge it is, or -1
    Edge getEdge (int band, bool high) const;
    void moveEdge (const Edge&, float hz);
    /** Where a reset puts an edge: its band as wide as a new one, or the middle of two joined bands. */
    float getUsualPlace (const Edge&) const;
    /** One end of the range a band listens to (it stops before the other one), or both back to the band's own range. */
    void setListeningEnd (int band, bool high, float hz);
    void listenToOwnRange (int band);

    /** Sets one parameter of a band as a step of its own. */
    void setValue (int band, const juce::String& suffix, float plainValue, const juce::String& name);
    /** All settings of a band but its place (used, edges) as text for the clipboard, and back. */
    juce::String copySettings (int band) const;
    bool pasteSettings (int band, const juce::String& text);
    static bool isSettingsText (const juce::String& text) { return text.startsWith ("<STMBBand"); }

    /** Starts / ends an undo step. Values reach the undo history a moment late on their own; this hands them over now, so
        neighbouring steps never mix. Use it around drags. */
    void beginStep (const juce::String& name);
    void endStep();

private:
    float get (int band, const char* suffix) const;
    void put (int band, const juce::String& suffix, float plainValue);
};

} // namespace stmb
