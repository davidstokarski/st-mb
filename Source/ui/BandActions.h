#pragma once
#include "../PluginProcessor.h"

namespace stmb
{

/** Everything the window does to bands, in one place (display, panel, strip and tests use it). Message thread. Each call is
    one undo step and one host gesture per parameter it changes. Bands never overlap; two bands whose edges are equal are
    joined (dragging that edge moves both). */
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

    /** Adds a band around hz inside the gap there (about two octaves wide, or what fits). Takes the lowest free slot, with
        default values. Returns the slot, or -1 (no slot, no room, hz inside a band). */
    int addBand (float hz);
    void removeBand (int band);
    /** Cuts a band in two joined bands at hz; the new one copies its settings. Returns the new slot or -1. */
    int splitBand (int band, float hz);
    /** Pulls two joined bands a little apart / joins neighbours by moving their edges to the middle of the gap. */
    void separate (int lowerBand);
    void join (int lowerBand);
};

} // namespace stmb
