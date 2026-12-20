#include "PluginEditor.h"
#include "ui/Style.h"

using namespace stmb;

StMbEditor::StMbEditor (StMbProcessor& p)
    : EditorBase (p, designWidth, designHeight), proc (p), display (p)
{
    header.setProductName ("MB");
    header.setLogoColour (st::Theme::get().silkMark);
    getContent().addAndMakeVisible (display);
    header.setBufferedToImage (true);
    header.toFront (false);

    display.onSelectionChanged = [this] (int b) { selectBand (b); };
    selectBand ((int) proc.uiState.getProperty ("selectedBand", -1));
    clock = std::make_unique<st::FrameClock> (display, [this] (double dt) { onFrame (dt); });
    relayout();
}

StMbEditor::~StMbEditor() { clock.reset(); }

void StMbEditor::selectBand (int band)
{
    if (band >= 0 && ! proc.isBandUsed (band)) band = -1;
    proc.uiState.setProperty ("selectedBand", band, nullptr);
    if (display.getSelectedBand() != band) display.setSelectedBand (band);
}

void StMbEditor::onFrame (double dt) { display.tick (dt); }

void StMbEditor::layout (juce::Rectangle<int>) { display.setBounds (0, displayY, designWidth, displayH); }

void StMbEditor::paintBackground (juce::Graphics& g, juce::Rectangle<int> area)
{
    // static: render once per physical scale, blit afterwards (it sits behind everything that animates)
    const float pixelScale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto full = getContent().getLocalBounds();
    if (backdrop.isNull() || std::abs (pixelScale - backdropScale) > 0.01f)
    {
        backdropScale = pixelScale;
        backdrop = juce::Image (juce::Image::RGB, juce::roundToInt ((float) full.getWidth() * pixelScale),
                                juce::roundToInt ((float) full.getHeight() * pixelScale), false);
        {
            juce::Graphics bg (backdrop);
            bg.addTransform (juce::AffineTransform::scale (pixelScale));
            style::paintBackdrop (bg, full.toFloat(), (float) headerHeight - 0.8f, (float) footerHeight);
        }
        // a trace of noise, so the long dark gradient shows no bands
        juce::Random rng (0x5717);
        juce::Image::BitmapData bd (backdrop, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < bd.height; ++y)
            for (int x = 0; x < bd.width; ++x)
            {
                auto* p = bd.getPixelPointer (x, y);
                const float n = rng.nextFloat() + rng.nextFloat() - 0.5f;
                for (int c = 0; c < 3; ++c) p[c] = (juce::uint8) juce::jlimit (0, 255, (int) std::floor ((float) p[c] + n));
            }
    }
    g.setOpacity (1.0f);
    g.drawImage (backdrop, area.toFloat(), juce::RectanglePlacement::stretchToFit);
}
