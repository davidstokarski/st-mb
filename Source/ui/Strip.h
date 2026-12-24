#pragma once
#include "../PluginProcessor.h"

namespace stmb
{

/** ST MB's card in the multiview (st::MultiView via StMbProcessor::createStripView): how far each band may go, in its
    colour, over the frequencies it covers, filled as far as it goes right now; the output spectrum behind. In the open
    card a band's pill moves its range (up and down) and brings its knobs. */
class BandStrip : public st::CardView
{
public:
    explicit BandStrip (StMbProcessor&);

    /** The band the knobs belong to, or -1 while there are no bands. */
    int getSelectedBand() const noexcept { return selected; }
    void selectBand (int band);

private:
    static constexpr int numPoints = 160;
    struct Band
    {
        bool used = false, on = true, up = false;
        float low = 0.0f, high = 0.0f, gain = 0.0f, range = 0.0f;
        int slope = 0;
        bool operator== (const Band& o) const noexcept
        {
            using juce::exactlyEqual;
            return used == o.used && on == o.on && up == o.up && slope == o.slope && exactlyEqual (low, o.low) && exactlyEqual (high, o.high)
                   && exactlyEqual (gain, o.gain) && exactlyEqual (range, o.range);
        }
    };

    StMbProcessor& proc;
    st::card::Spectrum spectrum;
    std::array<Band, kMaxBands> bands;
    std::array<std::array<float, (size_t) numPoints + 1>, kMaxBands> weights {};   // how much of a band's gain applies along the picture
    std::array<float, kMaxBands> change {};                                        // eased gain change (dB)
    int selected = -1;

    juce::Array<int> usedBands() const;
    static float zeroY (juce::Rectangle<float> r) { return r.getY() + r.getHeight() * 0.42f; }
    float pixelsPerDb (juce::Rectangle<float>) const;
    float centreOf (int band) const;
    juce::Point<float> getHandleCentre (int band, juce::Rectangle<float>) const;
    void showModeMenu();
    void paintPicture (juce::Graphics&, juce::Rectangle<float>, Mode) override;
    bool advance (double dt) override;
    Heading getHeading() const override;
    std::vector<Handle> getHandles (juce::Rectangle<float>) const override;
    std::vector<KnobSpec> getKnobs() const override;
};

} // namespace stmb
