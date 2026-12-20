#pragma once
#include "../PluginProcessor.h"

namespace stmb
{

/** ST MB's module in the multiview (st::MultiView via StMbProcessor::createStripView): the window's display in small (the
    gain line, the live gain change of every band in its colour, the output spectrum behind), a bypass switch, and
    Threshold, Range and Gain of one band. Click a band to turn the knobs to it.

    Other ST plug-ins render it off screen and forward the mouse, so it is knobs and self-handled clicks only. */
class BandStrip : public juce::Component, private juce::Timer
{
public:
    explicit BandStrip (StMbProcessor&);
    ~BandStrip() override;

    static int widthFor (int height);

    /** The band the knobs belong to, or -1 while there are no bands. */
    int getSelectedBand() const noexcept { return selected; }
    void selectBand (int band);
    /** Threshold, Range, Gain; none while there are no bands. */
    int getNumKnobs() const noexcept { return (int) knobs.size(); }
    st::Knob* getKnob (int i) noexcept { return juce::isPositiveAndBelow (i, (int) knobs.size()) ? knobs[(size_t) i].get() : nullptr; }
    /** Where a frequency is in the small display (to click a band). */
    juce::Point<float> getPointFor (float hz) const;
    /** One step of the animation (normally by its own timer). */
    void tick (double dt);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

private:
    static constexpr int numPoints = 120;
    using Curve = std::array<float, (size_t) numPoints>;

    /** What the picture depends on besides the live levels; it is only redrawn when something differs. */
    struct Look
    {
        struct Band
        {
            bool used = false, on = true;
            float low = 0.0f, high = 0.0f, gain = 0.0f, reach = 0.0f;   // reach: range, signed by the mode
            bool operator== (const Band& o) const noexcept
            {
                using juce::exactlyEqual;
                return used == o.used && on == o.on && exactlyEqual (low, o.low) && exactlyEqual (high, o.high)
                       && exactlyEqual (gain, o.gain) && exactlyEqual (reach, o.reach);
            }
        };
        std::array<Band, kMaxBands> bands;
        int slope = 0;
        bool bypassed = false;
        bool operator== (const Look&) const = default;
    };

    StMbProcessor& proc;
    std::unique_ptr<st::SpectrumAnalyzer> spectrum;
    std::vector<std::unique_ptr<st::Knob>> knobs;
    juce::Rectangle<int> viewArea, powerArea, knobArea;
    int selected = -1;
    Look look;
    std::array<Curve, kMaxBands> weights {};              // per band: how much of its gain applies along the display
    std::array<float, kMaxBands> change {}, light {};     // eased: gain change (dB), how bright the band is

    static int knobWidth (int height);
    static int viewWidth (int height);
    Look readLook() const;
    void setLook (const Look&);
    void rebuildKnobs();
    void toggleBypass();
    int bandAt (juce::Point<int>) const;
    float xOf (int point) const;
    float yOf (float db) const;
    /** One colour along x: `rest` where no band is, the bands' colours where they work, fading out at both ends. */
    juce::ColourGradient coloursAlong (juce::Colour rest, float bandAlpha) const;
    void timerCallback() override { tick (1.0 / 30.0); }
};

} // namespace stmb
