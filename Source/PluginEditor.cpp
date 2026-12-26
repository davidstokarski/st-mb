#include "PluginEditor.h"
#include "ui/Style.h"

using namespace stmb;

namespace
{
    const juce::Identifier selectedId ("selectedBand"), analyzerId ("analyzerMode");
    constexpr int glassReach = 20;        // so far beside the glass its blur still takes colours from
}

StMbEditor::StMbEditor (StMbProcessor& p)
    : EditorBase (p, designWidth, designHeight), proc (p), display (p),
      glass (display, [this] (juce::Graphics& g, juce::Rectangle<int>)
             {
                 g.setOrigin (0, -displayY);   // the pane paints in the display's coordinates
                 paintBackground (g, { 0, 0, designWidth, designHeight });
             }),
      panel (p), footer (p)
{
    header.setProductName ("MB");
    header.setLogoColour (st::Theme::get().silkMark);
    header.setMultiViewCallback ([this] { toggleMultiView(); });

    auto& content = getContent();
    for (juce::Component* c : { (juce::Component*) &display, (juce::Component*) &glass, (juce::Component*) &panel, (juce::Component*) &footer })
        content.addAndMakeVisible (c);
    glass.setBehindPainter ([this] (juce::Graphics& g) { display.paintScene (g); });   // without texts, pills and grips
    glass.setBackdropStandsStill (true);
    glass.setRadius (BandPanel::glassRadius);
    glass.setBufferedToImage (true);          // blurred again only when refreshGlass says so
    footer.setBufferedToImage (true);
    header.setBufferedToImage (true);
    header.toFront (false);

    display.onSelectionChanged = [this] (int b) { selectBand (b); };
    display.onTypeGain = [this] (int b)
    {
        selectBand (b);
        panel.typeGain();
    };
    panel.onClose = [this] { selectBand (-1); };
    footer.onAnalyzerMode = [this] (int m) { setAnalyzerMode (m); };

    setAnalyzerMode ((int) proc.uiState.getProperty (analyzerId, (int) BandDisplay::AnalyzerMode::prePost));
    for (int b = 0; b < kMaxBands; ++b) used[(size_t) b] = proc.isBandUsed (b);
    selectBand ((int) proc.uiState.getProperty (selectedId, -1));
    panel.finishMotion();                     // a window that opens shows its state at once

    clock = std::make_unique<st::FrameClock> (display, [this] (double dt) { onFrame (dt); });
    relayout();
}

StMbEditor::~StMbEditor()
{
    clock.reset();
    multiView.reset();
}

//==============================================================================
void StMbEditor::selectBand (int band)
{
    if (! juce::isPositiveAndBelow (band, kMaxBands) || ! proc.isBandUsed (band)) band = -1;
    proc.uiState.setProperty (selectedId, band, nullptr);
    if (display.getSelectedBand() != band) display.setSelectedBand (band);
    if (band != (panel.isOpen() ? panel.getBand() : -1)) panel.setBand (band);
}

void StMbEditor::setAnalyzerMode (int mode)
{
    mode = juce::jlimit (0, (int) BandDisplay::AnalyzerMode::prePost, mode);
    proc.uiState.setProperty (analyzerId, mode, nullptr);
    display.setAnalyzerMode ((BandDisplay::AnalyzerMode) mode);
    footer.setAnalyzerMode (mode);
    glass.repaint();
}

void StMbEditor::followState()
{
    // Bands come and go by gestures, presets, A/B, undo and the host. The panel never stays on a band that is gone, and
    // a band that appears on its own is the one being worked on.
    int added = -1, numAdded = 0, numRemoved = 0;
    for (int b = 0; b < kMaxBands; ++b)
    {
        const bool now = proc.isBandUsed (b);
        auto& before = used[(size_t) b];
        if (now && ! before) { added = b; ++numAdded; }
        if (! now && before) ++numRemoved;
        before = now;
    }
    if (numAdded == 1 && numRemoved == 0) selectBand (added);

    // a restored session (or a module in the multiview) writes the selection into uiState
    const int wanted = proc.uiState.getProperty (selectedId, -1);
    if (wanted != display.getSelectedBand() || (wanted >= 0 && ! proc.isBandUsed (wanted))) selectBand (wanted);
    if (const int mode = proc.uiState.getProperty (analyzerId, footer.getAnalyzerMode()); mode != footer.getAnalyzerMode()) setAnalyzerMode (mode);
}

void StMbEditor::onFrame (double dt)
{
    followState();
    display.tick (dt);
    panel.tick (dt);
    placePanel();
    refreshGlass (dt);
}

void StMbEditor::placePanel()
{
    const float shown = panel.getOpenness();
    glass.setVisible (shown > 0.0f);
    if (! juce::exactlyEqual (glass.getAlpha(), shown)) glass.setAlpha (shown);
    if (const int slide = panel.getSlide(); slide != placedSlide)
    {
        placedSlide = slide;
        panel.setBounds (BandPanel::getWindowBounds().translated (0, slide));
        glass.setGlassBounds (BandPanel::getGlassBounds().translated (0, slide));
        display.setPartBehindGlass (glass.getGlassBounds().translated (0, -displayY).expanded (glassReach).toFloat());
    }
}

void StMbEditor::refreshGlass (double dt)
{
    // The blur follows the moving display 20 times a second, and only when something has moved behind the glass.
    if (! glass.isVisible()) return;
    glassAge += dt;
    const std::pair now (display.getVersionBehindGlass(), glass.getPosition());
    if (now == glassShows || glassAge < 0.05) return;
    glassAge = 0.0;
    // nothing moves behind its lower part: there it stays as it is, unless the glass itself has moved
    const int moving = displayY + juce::roundToInt (BandRaster::bottom) + glassReach - glass.getY();
    glass.repaint (now.second == glassShows.second ? glass.getLocalBounds().withHeight (moving) : glass.getLocalBounds());
    glassShows = now;
}

//==============================================================================
bool StMbEditor::keyPressed (const juce::KeyPress& key)
{
    if (forwardingKey) return false;       // the display passed it on again
    if (EditorBase::keyPressed (key)) return true;
    {
        const juce::ScopedValueSetter<bool> once (forwardingKey, true);
        if (display.keyPressed (key)) return true;
    }
    if (key == juce::KeyPress::escapeKey && panel.isOpen())
    {
        selectBand (-1);
        return true;
    }
    return false;
}

void StMbEditor::toggleMultiView()
{
    if (multiView != nullptr) { multiView.reset(); return; }
    st::MultiView::Options o;
    o.leftmostKind = "ST MB";
    multiView = std::make_unique<st::MultiView> (proc, o);
    multiView->onClose = [this]
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<StMbEditor> (this)]
        {
            if (safe != nullptr && safe->multiView != nullptr) safe->toggleMultiView();
        });
    };
    getContent().addAndMakeVisible (*multiView);
    multiView->setBounds (getContent().getLocalBounds());
    multiView->toFront (true);
}

void StMbEditor::layout (juce::Rectangle<int>)
{
    const auto all = getContent().getLocalBounds();
    display.setBounds (0, displayY, designWidth, displayH);
    footer.setBounds (all.withTop (designHeight - footerHeight));
    placedSlide = -1;
    placePanel();
    if (multiView != nullptr) multiView->setBounds (all);
}

void StMbEditor::paintBackground (juce::Graphics& g, juce::Rectangle<int> area)
{
    // static: render once per physical scale, blit afterwards (it sits behind everything that animates)
    const float pixelScale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto full = getContent().getLocalBounds();
    if (backdrop.isNull() || std::abs (pixelScale - backdropScale) > 0.01f)
    {
        backdropScale = pixelScale;
        backdrop = juce::Image (juce::Image::RGB, juce::roundToInt ((float) full.getWidth() * pixelScale),
                                juce::roundToInt ((float) full.getHeight() * pixelScale), true);   // (its last row may be half covered)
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
