#pragma once
#include "PluginProcessor.h"
#include "ui/BandDisplay.h"

class StMbEditor : public st::EditorBase
{
public:
    explicit StMbEditor (StMbProcessor&);
    ~StMbEditor() override;

    static constexpr int designWidth = 1040, designHeight = 690;
    /** The display covers the whole window width below the header and reaches down behind the panel. */
    static constexpr int displayY = 43, displayH = 607, footerHeight = 40;

    stmb::BandDisplay& getDisplay() noexcept { return display; }
    /** Selects a band (-1 = none) everywhere: display, panel, uiState "selectedBand". */
    void selectBand (int band);
    /** Recording / tests: stops the display clock; frames are then advanced with stepFrame (deterministic). */
    void driveFramesManually() { clock.reset(); }
    void stepFrame (double dt) { onFrame (dt); }

private:
    StMbProcessor& proc;
    stmb::BandDisplay display;
    std::unique_ptr<st::FrameClock> clock;
    juce::Image backdrop;
    float backdropScale = 0.0f;

    void layout (juce::Rectangle<int> body) override;
    void paintBackground (juce::Graphics&, juce::Rectangle<int> area) override;
    void onFrame (double dt);
};
