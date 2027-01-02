#include "Strip.h"

namespace stmb
{

BandStrip::BandStrip (StMbProcessor& p) : CardView (p), proc (p), spectrum (p.postAnalyzer)
{
    advance (0.0);
    selectBand ((int) proc.uiState.getProperty ("selectedBand", -1));   // starts with the band the window shows
}

juce::Array<int> BandStrip::usedBands() const
{
    juce::Array<int> used;
    for (int b = 0; b < kMaxBands; ++b) if (bands[(size_t) b].used) used.add (b);
    std::sort (used.begin(), used.end(), [this] (int a, int b) { return bands[(size_t) a].low < bands[(size_t) b].low; });
    return used;
}

void BandStrip::selectBand (int band)
{
    const auto used = usedBands();
    selected = used.contains (band) ? band : used.isEmpty() ? -1 : used[0];
}

bool BandStrip::advance (double dt)
{
    bool changed = false;
    for (int b = 0; b < kMaxBands; ++b)
    {
        const auto i = (size_t) b;
        const auto s = proc.getBandSettings (b);
        Band next;
        if (s.used) next = { true, ! s.bypass && ! s.mute, s.mode == (int) stmb::Mode::compressUp || s.mode == (int) stmb::Mode::expandUp, s.lowHz, s.highHz, s.gainDb, s.rangeDb, (int) proc.getSlope() };
        if (! (next == bands[i]))
        {
            if (next.used)
                for (int k = 0; k <= numPoints; ++k)
                    weights[i][(size_t) k] = bandWeight (st::card::hzAt ((float) k / (float) numPoints), next.low, next.high, (Slope) next.slope);
            bands[i] = next;
            changed = true;
        }
        float target = next.used && next.on ? proc.getEngine().meters[i].gainChangeDb.load() : 0.0f;
        if (! std::isfinite (target)) target = 0.0f;
        const float before = change[i];
        change[i] += (target - change[i]) * (float) (1.0 - std::exp (-dt / (std::abs (target) > std::abs (change[i]) ? 0.02 : 0.12)));   // quick to show, slow to let go
        if (std::abs (target - change[i]) < 0.01f) change[i] = target;
        changed = changed || std::abs (change[i] - before) > 0.0f;
    }
    if (! isDragging()) selectBand (selected);     // the band may be gone, or the first one new
    return (getMode() != st::CardView::Mode::small && spectrum.update (dt)) || changed;
}

float BandStrip::pixelsPerDb (juce::Rectangle<float> r) const { return 0.4f * r.getHeight() / 12.0f; }

float BandStrip::centreOf (int b) const
{
    const auto& s = bands[(size_t) b];
    return 0.5f * (juce::jmax (0.0f, st::card::positionOf (s.low)) + juce::jmin (1.0f, st::card::positionOf (s.high)));
}

void BandStrip::paintPicture (juce::Graphics& g, juce::Rectangle<float> r, st::CardView::Mode mode)
{
    const auto& t = st::Theme::get();
    const bool small = mode == st::CardView::Mode::small, open = mode == st::CardView::Mode::open;
    const float z = zeroY (r), scale = pixelsPerDb (r), top = r.getY() + (small ? 26.0f : 6.0f), bottom = r.getBottom() - (small ? 3.0f : 5.0f);
    if (! small)
    {
        st::card::grid (g, r, false);
        g.setColour (t.spectrum.withAlpha (0.1f));
        g.fillPath (st::card::filled (spectrum.line (r.withTrimmedTop (r.getHeight() * 0.5f)), r.getBottom()));
    }

    const auto used = usedBands();
    for (int b : used)
    {
        const auto i = (size_t) b;
        const auto& s = bands[i];
        const auto colour = bandColour (b).withMultipliedAlpha (s.on ? 1.0f : 0.35f);
        auto shape = [&] (float db)
        {
            return st::card::line (numPoints, [&] (float x)
            {
                const float weight = weights[i][(size_t) juce::roundToInt (x * (float) numPoints)];
                return juce::Point<float> (r.getX() + x * r.getWidth(), juce::jlimit (top, bottom, z - db * weight * scale));
            });
        };
        const float reach = s.up ? s.range : -s.range;
        for (float part : { 1.0f, 0.66f, 0.33f })
        {
            const auto edge = shape (reach * part);
            g.setColour (colour.withMultipliedAlpha (0.09f));
            g.fillPath (st::card::filled (edge, z));
            if (part < 1.0f && small) continue;
            g.setColour (colour.withMultipliedAlpha (part < 1.0f ? 0.22f : 0.75f));
            // only where the band is, so its line doesn't run along the zero line
            const juce::Graphics::ScopedSaveState state (g);
            const auto body = edge.getBounds();
            g.reduceClipRegion ((reach > 0.0f ? body.withBottom (z - 0.8f) : body.withTop (z + 0.8f)).expanded (0.0f, 2.0f).withTrimmedTop (reach > 0.0f ? 0.0f : 2.0f).withTrimmedBottom (reach > 0.0f ? 2.0f : 0.0f).getSmallestIntegerContainer());
            g.strokePath (edge, juce::PathStrokeType (part < 1.0f ? 1.0f : 1.8f));
        }
        if (std::abs (change[i]) > 0.05f)
        {
            g.setColour (colour.withMultipliedAlpha (0.5f));
            g.fillPath (st::card::filled (shape (change[i]), z));
        }
    }
    st::paint::fadedLine (g, { r.getX(), z }, { r.getRight(), z }, t.curve.withAlpha (0.55f), 1.3f, 0.08f);
    if (small) return;

    for (int k = 0; k < used.size(); ++k)
    {
        const int b = used[k];
        const auto& s = bands[(size_t) b];
        const float x = r.getX() + centreOf (b) * r.getWidth(), reach = s.up ? s.range : -s.range;
        const float width = (juce::jmin (1.0f, st::card::positionOf (s.high)) - juce::jmax (0.0f, st::card::positionOf (s.low))) * r.getWidth();
        if (open || width > 28.0f)
        {
            const auto at = getHandleCentre (b, r);
            st::card::pill (g, open ? at : juce::Point<float> (x, z), bandColour (b).withMultipliedAlpha (s.on ? 1.0f : 0.45f), open && b == selected, open, open && activeHandle() == k);
        }
        if (width > 34.0f && r.getWidth() > 170.0f)
        {
            const float live = change[(size_t) b], y = open ? z - 7.0f : juce::jlimit (z - 12.0f, bottom, z - reach * scale + (s.up ? -6.0f : 16.0f));
            if (open ? std::abs (live) > 0.05f : true)
                st::card::text (g, st::card::signedText (open ? live : reach), x, y, 12.0f, t.text, juce::Justification::horizontallyCentred);
        }
    }
    if (used.isEmpty()) st::card::text (g, "No bands", r.getCentreX(), r.getBottom() - 12.0f, 12.0f, t.textFaint, juce::Justification::horizontallyCentred);
}

juce::Point<float> BandStrip::getHandleCentre (int b, juce::Rectangle<float> r) const
{
    const auto& s = bands[(size_t) b];
    const float range = proc.param (ids::band (b, "range")).convertFrom0to1 (proc.param (ids::band (b, "range")).getValue());
    return { r.getX() + centreOf (b) * r.getWidth(), juce::jlimit (r.getY() + 9.0f, r.getBottom() - 9.0f, zeroY (r) - (s.up ? range : -range) * pixelsPerDb (r)) };
}

std::vector<st::CardView::Handle> BandStrip::getHandles (juce::Rectangle<float> r) const
{
    std::vector<Handle> handles;
    for (int b : usedBands())
    {
        Handle h;
        h.area = juce::Rectangle<float> (42.0f, 22.0f).withCentre (getHandleCentre (b, r));
        h.name = "Band " + juce::String (b + 1) + " Range";
        h.y = &proc.param (ids::band (b, "range"));
        h.yValue = [z = zeroY (r), scale = pixelsPerDb (r), up = bands[(size_t) b].up] (float y) { return juce::jmax (0.0f, (up ? z - y : y - z) / scale); };
        h.press = [this, b] { const_cast<BandStrip*> (this)->selected = b; };
        handles.push_back (std::move (h));
    }
    return handles;
}

st::CardView::Heading BandStrip::getHeading() const
{
    if (selected < 0) return { "No Bands", {}, st::Theme::get().accent, {} };
    const auto used = usedBands();
    return { getModeNames()[proc.getBandSettings (selected).mode], "Band " + juce::String (used.indexOf (selected) + 1) + " of " + juce::String (used.size()), bandColour (selected),
             [self = const_cast<BandStrip*> (this)] { self->showModeMenu(); } };
}

std::vector<st::CardView::KnobSpec> BandStrip::getKnobs() const
{
    if (selected < 0) return { { &proc.param (ids::mix), "Mix" }, { &proc.param (ids::outputGain), "Output", {}, true } };
    auto band = [this] (const char* suffix) { return &proc.param (ids::band (selected, suffix)); };
    auto db = [] (float v) { return st::card::signedText (v); };
    return { { band ("threshold"), "Threshold", {}, false, db }, { band ("range"), "Range", {}, false, [] (float v) { return juce::String (v, 1) + " dB"; } }, { band ("attack"), "Attack" },
             { band ("release"), "Release", {}, false, {}, {}, band ("release_fast") }, { band ("ratio"), "Ratio" }, { band ("gain"), "Gain", {}, true, db } };
}

void BandStrip::showModeMenu()
{
    if (selected < 0) return;
    juce::PopupMenu m;
    const auto names = getModeNames();
    const int now = proc.getBandSettings (selected).mode;
    for (int i = 0; i < names.size(); ++i)
        m.addItem (juce::PopupMenu::Item (names[i]).setTicked (i == now).setAction ([safe = juce::Component::SafePointer<BandStrip> (this), band = selected, i]
        {
            if (safe == nullptr) return;
            safe->proc.undoManager.beginNewTransaction ("Mode");
            safe->setValue (safe->proc.param (ids::band (band, "mode")), (float) i);
            safe->tick (0.0);
        }));
    st::showMenu (m, this, {}, true);
}

} // namespace stmb
