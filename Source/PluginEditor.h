#pragma once
#include "PluginProcessor.h"
#include "ui/BandDisplay.h"
#include "ui/Panels.h"

class StMbEditor : public st::EditorBase
{
public:
    explicit StMbEditor (StMbProcessor&);
    ~StMbEditor() override;

    static constexpr int designWidth = 1040, designHeight = 690;
    /** The display covers the whole window width below the header and reaches down behind the panel. */
    static constexpr int displayY = 43, displayH = 607, footerHeight = 40;

    stmb::BandDisplay& getDisplay() noexcept { return display; }
    stmb::BandPanel& getPanel() noexcept { return panel; }
    stmb::FooterBar& getFooter() noexcept { return footer; }

    /** Selects a band (-1 = none) everywhere: display, panel, uiState "selectedBand". */
    void selectBand (int band);
    /** The analyser's mode (BandDisplay::AnalyzerMode) everywhere: display, footer, uiState "analyzerMode". */
    void setAnalyzerMode (int mode);

    void openMultiView() { if (multiView == nullptr) toggleMultiView(); }
    st::MultiView* getMultiView() noexcept { return multiView.get(); }

    /** Esc closes the panel; what the window does not use itself (Delete ...) goes to the display. */
    bool keyPressed (const juce::KeyPress&) override;

    /** Recording / tests: stops the display clock; frames are then advanced with stepFrame (deterministic). */
    void driveFramesManually() { clock.reset(); }
    void stepFrame (double dt) { onFrame (dt); }

private:
    StMbProcessor& proc;
    stmb::BandDisplay display;
    st::FrostPane glass;                // the display shows through the panel, blurred
    stmb::BandPanel panel;
    stmb::FooterBar footer;
    std::unique_ptr<st::MultiView> multiView;
    std::unique_ptr<st::FrameClock> clock;
    juce::Image backdrop;
    float backdropScale = 0.0f;

    std::array<bool, stmb::kMaxBands> used {};
    double glassAge = 0.0;
    std::pair<juce::uint32, juce::Point<int>> glassShows { 0, { -1, -1 } };      // the version of what is behind it, and where it was
    int placedSlide = -1;
    bool forwardingKey = false;

    void layout (juce::Rectangle<int> body) override;
    void paintBackground (juce::Graphics&, juce::Rectangle<int> area) override;
    void onFrame (double dt);
    void followState();
    void placePanel();
    void refreshGlass (double dt);
    void toggleMultiView();
};
