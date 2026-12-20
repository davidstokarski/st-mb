#pragma once
#include "BandActions.h"

namespace stmb
{

/** The window behind everything: analyser in the bands' colours, the gain line with a pill per band, live gain change as
    threads below the line, dotted range, edges with grips, joints and the + in the gaps. Placeholder: the display work
    replaces the inside; this interface stays. */
class BandDisplay : public juce::Component
{
public:
    explicit BandDisplay (StMbProcessor&);

    /** The selection changed by a gesture in the display: a slot, or -1 for none. */
    std::function<void (int band)> onSelectionChanged;
    /** Double-click on a band's pill: its gain wants to be typed. */
    std::function<void (int band)> onTypeGain;
    void setSelectedBand (int band);
    int getSelectedBand() const noexcept { return selected; }

    enum class AnalyzerMode { off, pre, post, prePost };
    void setAnalyzerMode (AnalyzerMode);

    /** Called by the editor on every display frame. */
    void tick (double dt);
    /** What lies behind glass: analyser, shapes and lines without texts, pills and grips (display coordinates). */
    void paintScene (juce::Graphics&);

    void paint (juce::Graphics&) override;

private:
    StMbProcessor& proc;
    BandActions actions;
    int selected = -1;
    AnalyzerMode analyzerMode = AnalyzerMode::prePost;
};

} // namespace stmb
