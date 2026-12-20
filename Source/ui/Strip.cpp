#include "Strip.h"

namespace stmb
{

namespace
{
    constexpr int pad = 12, powerColumn = 30;
    constexpr float octaves = 9.965784f;   // 20 Hz .. 20 kHz
    float hzAt (float position) { return limits::freqMin * std::exp2 (octaves * position); }
    float positionOf (float hz) { return std::log2 (hz / limits::freqMin) / octaves; }

    juce::Path line (const std::vector<juce::Point<float>>& points)
    {
        juce::Path p;
        p.preallocateSpace (3 * (int) points.size() + 8);
        for (size_t i = 0; i < points.size(); ++i)
            if (i == 0) p.startNewSubPath (points[i]); else p.lineTo (points[i]);
        return p;
    }
}

BandStrip::BandStrip (StMbProcessor& p) : proc (p)
{
    st::SpectrumAnalyzer::Options o;
    o.fftOrder = 11;
    o.hopSize = 1024;
    o.numDisplayPoints = numPoints;
    o.minHz = limits::freqMin;
    o.maxHz = limits::freqMax;
    o.nonConsuming = true;   // never takes samples away from the window's analyser
    spectrum = std::make_unique<st::SpectrumAnalyzer> (proc.postAnalyzer, o);

    setLook (readLook());
    selectBand ((int) proc.uiState.getProperty ("selectedBand", -1));   // starts with the band the window shows
    for (int b = 0; b < kMaxBands; ++b) light[(size_t) b] = b == selected ? 1.0f : 0.0f;
    startTimerHz (30);
}

BandStrip::~BandStrip() { stopTimer(); }

int BandStrip::knobWidth (int h) { return juce::jlimit (52, 72, juce::roundToInt ((float) h * 0.42f)); }
int BandStrip::viewWidth (int h) { return juce::jlimit (180, 400, juce::roundToInt ((float) h * 2.1f)); }
int BandStrip::widthFor (int h) { return powerColumn + viewWidth (h) + pad + 3 * knobWidth (h) + pad; }

void BandStrip::resized()
{
    auto r = getLocalBounds();
    powerArea = juce::Rectangle<int> (r.getX() + 4, r.getY() + 4, 20, 20);
    r.removeFromLeft (powerColumn);
    r.removeFromRight (pad);
    const int kw = knobWidth (getHeight());
    knobArea = r.removeFromRight (3 * kw);
    r.removeFromRight (pad);
    viewArea = r.reduced (0, 6);

    const int kh = juce::jmin (knobArea.getHeight() - 8, kw + 18);
    auto row = knobArea.withSizeKeepingCentre (knobArea.getWidth(), kh);
    for (auto& k : knobs) k->setBounds (row.removeFromLeft (kw));
}

float BandStrip::xOf (int i) const { return (float) viewArea.getX() + (float) viewArea.getWidth() * (float) i / (float) (numPoints - 1); }

float BandStrip::yOf (float db) const
{
    // 0 dB a third of the way down: room for a boost above, for the gain change and the spectrum below
    const auto v = viewArea.toFloat();
    return juce::jlimit (v.getY() + 2.0f, v.getBottom() - 2.0f, v.getY() + v.getHeight() * (0.34f - 0.0225f * db));
}

juce::Point<float> BandStrip::getPointFor (float hz) const
{
    const auto v = viewArea.toFloat();
    return { v.getX() + v.getWidth() * juce::jlimit (0.0f, 1.0f, positionOf (hz)), v.getCentreY() };
}

//==============================================================================
BandStrip::Look BandStrip::readLook() const
{
    Look l;
    for (int i = 0; i < kMaxBands; ++i)
    {
        const auto s = proc.getBandSettings (i);
        const bool up = s.mode == (int) Mode::compressUp || s.mode == (int) Mode::expandUp;
        auto& b = l.bands[(size_t) i];
        if (s.used) b = { true, ! s.bypass && ! s.mute, s.lowHz, s.highHz, s.bypass ? 0.0f : s.gainDb, up ? s.rangeDb : -s.rangeDb };
    }
    l.slope = (int) proc.getSlope();
    l.bypassed = proc.getEngineSettings().bypass;
    return l;
}

void BandStrip::setLook (const Look& next)
{
    for (int b = 0; b < kMaxBands; ++b)
    {
        const auto& n = next.bands[(size_t) b];
        const auto& o = look.bands[(size_t) b];
        if (! n.used || (o.used && juce::approximatelyEqual (n.low, o.low) && juce::approximatelyEqual (n.high, o.high) && next.slope == look.slope)) continue;
        for (int i = 0; i < numPoints; ++i)
            weights[(size_t) b][(size_t) i] = bandWeight (hzAt ((float) i / (float) (numPoints - 1)), n.low, n.high, (Slope) next.slope);
    }
    look = next;
}

void BandStrip::selectBand (int band)
{
    auto used = [this] (int b) { return juce::isPositiveAndBelow (b, kMaxBands) && look.bands[(size_t) b].used; };
    if (! used (band))
    {
        band = -1;
        for (int b = kMaxBands; --b >= 0;) if (used (b)) band = b;
    }
    if (band == selected) return;
    selected = band;
    rebuildKnobs();
    repaint();
}

void BandStrip::rebuildKnobs()
{
    knobs.clear();
    if (selected < 0) return;
    const std::pair<const char*, const char*> controls[] = { { "threshold", "Thresh" }, { "range", "Range" }, { "gain", "Gain" } };
    for (auto& [suffix, label] : controls)
    {
        auto k = std::make_unique<st::Knob> (proc.param (ids::band (selected, suffix)), &proc.undoManager, label);
        k->setSize (st::Knob::Size::small);
        k->setColour (bandColour (selected));
        k->setBipolar (juce::String (suffix) == "gain");
        addAndMakeVisible (*k);
        knobs.push_back (std::move (k));
    }
    resized();
}

void BandStrip::tick (double dt)
{
    const auto next = readLook();
    bool changed = ! (next == look);
    if (changed) setLook (next);
    selectBand (selected);   // the band may be gone, or the first one new

    auto ease = [dt] (float& v, float target, double seconds)
    {
        const float before = v;
        v += (target - v) * (float) (1.0 - std::exp (-dt / seconds));
        if (std::abs (target - v) < 0.01f) v = target;
        return std::abs (v - before) > 0.0f;
    };
    for (int b = 0; b < kMaxBands; ++b)
    {
        const auto i = (size_t) b;
        float target = look.bands[i].used && ! look.bypassed ? proc.getEngine().meters[i].gainChangeDb.load() : 0.0f;
        if (! std::isfinite (target)) target = 0.0f;
        changed |= ease (change[i], target, std::abs (target) > std::abs (change[i]) ? 0.02 : 0.12);   // quick to show, slow to let go
        changed |= ease (light[i], b == selected ? 1.0f : 0.0f, 0.08);
    }
    changed |= spectrum->update (dt);
    if (changed) repaint (viewArea.expanded (2).getUnion (powerArea));
}

//==============================================================================
juce::ColourGradient BandStrip::coloursAlong (juce::Colour rest, float bandAlpha) const
{
    const auto v = viewArea.toFloat();
    juce::ColourGradient g (rest.withAlpha (0.0f), v.getX(), 0.0f, rest.withAlpha (0.0f), v.getRight(), 0.0f, false);
    for (int i = 1; i < numPoints - 1; ++i)
    {
        float red = 0.0f, green = 0.0f, blue = 0.0f, alpha = 0.0f, sum = 0.0f;
        for (int b = 0; b < kMaxBands; ++b)
        {
            const auto& band = look.bands[(size_t) b];
            const float w = band.used ? weights[(size_t) b][(size_t) i] : 0.0f;
            if (w < 0.004f) continue;
            const auto c = bandColour (b);
            const float a = bandAlpha * (band.on && ! look.bypassed ? 0.66f + 0.34f * light[(size_t) b] : 0.3f);
            red += w * c.getFloatRed();  green += w * c.getFloatGreen();  blue += w * c.getFloatBlue();  alpha += w * a;  sum += w;
        }
        auto c = rest;
        if (sum > 0.0f)
            c = rest.interpolatedWith (juce::Colour::fromFloatRGBA (red / sum, green / sum, blue / sum, alpha / sum), juce::jmin (1.0f, sum));
        const float along = (float) i / (float) (numPoints - 1), ends = juce::jmin (1.0f, 16.0f * juce::jmin (along, 1.0f - along));
        g.addColour (along, c.withMultipliedAlpha (ends));
    }
    return g;
}

void BandStrip::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    g.setColour (t.bg1);
    g.fillRect (getLocalBounds());
    st::icons::draw (g, st::icons::Icon::power, powerArea.toFloat().reduced (3.0f), look.bypassed ? t.warning : t.silkInkQuiet, 1.4f);

    const auto v = viewArea.toFloat();
    std::vector<juce::Point<float>> points ((size_t) numPoints);
    const float unit = juce::jlimit (0.8f, 1.2f, v.getHeight() / 115.0f);

    // the output spectrum, in the colours of the bands it lies in, sinking into the ground
    {
        const auto& level = spectrum->getLevelsDb();
        const float top = v.getY() + v.getHeight() * 0.42f, depth = v.getBottom() - top;
        for (int i = 0; i < numPoints; ++i)
        {
            const float db = i < (int) level.size() ? level[(size_t) i] : -120.0f;
            points[(size_t) i] = { xOf (i), top + depth * juce::jlimit (0.0f, 1.0f, (db + 12.0f) / -78.0f) };
        }
        auto body = line (points);
        g.setGradientFill (coloursAlong (t.spectrum.withAlpha (0.22f), 0.5f));
        g.strokePath (body, juce::PathStrokeType (unit));
        body.lineTo (v.getBottomRight());
        body.lineTo (v.getBottomLeft());
        body.closeSubPath();
        g.setGradientFill (coloursAlong (t.spectrum.withAlpha (0.09f), 0.26f));
        g.fillPath (body);
        g.setGradientFill (juce::ColourGradient (t.bg1.withAlpha (0.0f), 0.0f, top + depth * 0.35f, t.bg1, 0.0f, v.getBottom(), false));
        g.fillRect (v.withTop (top + depth * 0.35f).expanded (1.0f, 1.0f));
    }

    // the gain line, and the live gain change as threads between it and where the level is now
    Curve still {}, moved {};
    bool any = false;
    for (int b = 0; b < kMaxBands; ++b)
        if (const auto& band = look.bands[(size_t) b]; band.used)
        {
            any = true;
            for (size_t i = 0; i < (size_t) numPoints; ++i)
            {
                still[i] += band.gain * weights[(size_t) b][i];
                moved[i] += change[(size_t) b] * weights[(size_t) b][i];
            }
        }
    auto curve = [&] (float amount)
    {
        for (int i = 0; i < numPoints; ++i) points[(size_t) i] = { xOf (i), yOf (still[(size_t) i] + amount * moved[(size_t) i]) };
        return line (points);
    };
    const auto neutral = t.silkMark.withAlpha (0.75f), none = t.silkMark.withAlpha (0.0f);
    const auto gainLine = curve (0.0f);
    if (any)
    {
        auto area = curve (1.0f);
        g.setGradientFill (coloursAlong (none, 0.85f));
        g.strokePath (area, juce::PathStrokeType (unit, juce::PathStrokeType::curved));
        for (int i = numPoints; --i >= 0;) area.lineTo (xOf (i), yOf (still[(size_t) i]));
        area.closeSubPath();
        g.setGradientFill (coloursAlong (none, 0.22f));
        g.fillPath (area);
        g.setGradientFill (coloursAlong (none, 0.3f));
        for (float amount : { 0.25f, 0.5f, 0.75f }) g.strokePath (curve (amount), juce::PathStrokeType (0.7f * unit));
    }
    if (selected >= 0 && look.bands[(size_t) selected].on && ! look.bypassed)
    {
        // how far the selected band may go
        const auto& w = weights[(size_t) selected];
        juce::Path reach, dots;
        bool open = false;
        for (int i = 0; i < numPoints; ++i)
        {
            if (w[(size_t) i] < 0.02f) { open = false; continue; }
            const juce::Point<float> p (xOf (i), yOf (still[(size_t) i] + look.bands[(size_t) selected].reach * w[(size_t) i]));
            if (open) reach.lineTo (p); else reach.startNewSubPath (p);
            open = true;
        }
        const float dashes[] = { 1.2f, 3.2f };
        if (! reach.isEmpty())
        {
            juce::PathStrokeType (0.9f * unit, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createDashedStroke (dots, reach, dashes, 2);
            const auto dotted = bandColour (selected).withAlpha (0.5f), gone = dotted.withAlpha (0.0f);
            juce::ColourGradient ends (gone, v.getX(), 0.0f, gone, v.getRight(), 0.0f, false);   // an open band reaches the ends
            ends.addColour (0.06, dotted);
            ends.addColour (0.94, dotted);
            g.setGradientFill (ends);
            g.fillPath (dots);
        }
    }
    g.setGradientFill (coloursAlong (neutral, 1.0f));
    g.strokePath (gainLine, juce::PathStrokeType (1.5f * unit, juce::PathStrokeType::curved));

    if (! any)
    {
        g.setFont (st::fonts::medium (12.0f));
        g.setColour (t.textFaint);
        g.drawText ("No bands", knobArea, juce::Justification::centred, false);
    }
}

//==============================================================================
int BandStrip::bandAt (juce::Point<int> p) const
{
    if (! viewArea.contains (p)) return -1;
    const float hz = hzAt ((float) (p.x - viewArea.getX()) / (float) juce::jmax (1, viewArea.getWidth()));
    for (int b = 0; b < kMaxBands; ++b)
        if (const auto& band = look.bands[(size_t) b]; band.used && hz >= band.low && hz <= band.high) return b;
    return -1;
}

void BandStrip::mouseMove (const juce::MouseEvent& e)
{
    const bool clickable = powerArea.expanded (2).contains (e.getPosition()) || bandAt (e.getPosition()) >= 0;
    setMouseCursor (clickable ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void BandStrip::mouseDown (const juce::MouseEvent& e)
{
    if (powerArea.expanded (2).contains (e.getPosition())) toggleBypass();
    else if (const int band = bandAt (e.getPosition()); band >= 0) selectBand (band);
}

void BandStrip::toggleBypass()
{
    auto& p = proc.param (ids::bypass);
    proc.undoManager.beginNewTransaction ("Bypass");
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.getValue() > 0.5f ? 0.0f : 1.0f);
    p.endChangeGesture();
    tick (0.0);
}

} // namespace stmb
