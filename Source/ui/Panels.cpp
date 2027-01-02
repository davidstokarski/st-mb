#include "Panels.h"

namespace stmb
{

namespace
{
    // How fast things glide (1 / time constant, seconds)
    constexpr float valueSpeed = 18.0f, inkSpeed = 12.0f, textSpeed = 16.0f, openSpeed = 15.0f;

    const juce::PathStrokeType roundStroke (float width) { return { width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded }; }
    juce::Font labelFont() { return st::fonts::semibold (12.4f); }

    /** Bounds for a control that paints itself at a place between pixels: whole pixels around it; `face` is the place
        in the control's own coordinates. */
    juce::Rectangle<float> placeFace (juce::Component& c, juce::Rectangle<float> r)
    {
        const auto b = r.expanded (0.5f).getSmallestIntegerContainer();
        c.setBounds (b);
        return r - b.getPosition().toFloat();
    }

    bool turnsUp (int mode) { return mode == (int) Mode::compressUp || mode == (int) Mode::expandUp; }
}

//==============================================================================
EasedKnob::EasedKnob (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& label, const BandInk& i)
    : st::Knob (p, um, label), ink (i), shown (getDialPosition())
{
}

void EasedKnob::ease (double dt)
{
    const float target = getDialPosition();
    if (juce::exactlyEqual (shown, target)) return;
    shown += (target - shown) * (1.0f - std::exp (-valueSpeed * (float) dt));
    if (std::abs (target - shown) < 5.0e-4f) shown = target;
    repaint();
}

void EasedKnob::mouseDrag (const juce::MouseEvent& e)
{
    const float before = getDialPosition();
    st::Knob::mouseDrag (e);
    shown += getDialPosition() - before;   // a knob still gliding from a click or another band keeps gliding
    if (std::abs (shown - getDialPosition()) < 0.02f) shown = getDialPosition();
}

//==============================================================================
PanelKnob::PanelKnob (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& label, const BandInk& i, bool arcFromCentre)
    : EasedKnob (p, um, label, i), caption (label), fromCentre (arcFromCentre)
{
}

void PanelKnob::place (float centreX, float centreY, int width)
{
    const int top = (int) std::floor (centreY - radius - 3.0f), x = juce::roundToInt (centreX - (float) width * 0.5f);
    centre = { centreX - (float) x, centreY - (float) top };
    setBounds (x, top, width, juce::roundToInt (centre.y + captionBaseline - 3.6f + (float) captionHeight * 0.5f));
    repaint();
}

void PanelKnob::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool hot = isShowingValue();
    style::paintKnobFace (g, centre, radius, hot ? 0.045f : 0.0f);

    const float angle = style::knobAngle (shown);
    g.setColour (ink.colour);
    if (fromCentre && std::abs (angle) < 0.01f)
    {
        juce::Path mark;      // zero: a short mark instead of an arc
        style::addRadial (mark, centre, 0.0f, radius - 5.44f, radius - 2.8f);
        g.strokePath (mark, roundStroke (2.24f));
    }
    else
        style::strokeArc (g, centre, radius - 4.0f, fromCentre ? 0.0f : -style::knobTravel, angle, 2.24f);

    g.setColour (hot ? t.text : t.silkInk);
    style::textOn (g, hot ? getValueText() : caption, labelFont(), centre.x, centre.y + captionBaseline);
}

//==============================================================================
ThresholdDial::ThresholdDial (StMbProcessor& p, int b, const BandInk& i)
    : EasedKnob (p.param (ids::band (b, "threshold")), &p.undoManager, "Threshold", i), proc (p), band (b)
{
    setTooltip ("Threshold: the level where the band starts to work. The ring shows the live gain change.");
}

void ThresholdDial::carryFrom (const ThresholdDial& d)
{
    live = d.live;
    lit = d.lit;
    liveText = d.liveText;
    lastAudio = d.lastAudio;
    sinceAudio = d.sinceAudio;
    base = d.base;
    baseScale = d.baseScale;
}

bool ThresholdDial::hitTest (int x, int y)
{
    return middle().getDistanceFrom ({ (float) x, (float) y }) <= outerRadius;
}

void ThresholdDial::childBoundsChanged (juce::Component* child)
{
    // the text field for typing a value opens over the number (st::Knob puts it at the bottom edge)
    const auto place = juce::Rectangle<int> (66, 24).withCentre ({ size / 2, juce::roundToInt (centreY - 4.0f) });
    if (child != nullptr && child->getBounds() != place) child->setBounds (place);
}

void ThresholdDial::addTick (juce::Path& p, int i) const
{
    style::addRadial (p, middle(), style::knobAngle ((float) i / (float) (numTicks - 1)), 54.2f, i % 12 == 0 ? 63.9f : 60.2f);
}

juce::Rectangle<int> ThresholdDial::tickArea (int first, int last) const
{
    juce::Path p;
    for (int i = juce::jmax (0, first); i <= juce::jmin (numTicks - 1, last); ++i) addTick (p, i);
    return p.getBounds().expanded (2.0f).getSmallestIntegerContainer();
}

void ThresholdDial::tick (double dt)
{
    // a host that stops calling us leaves the last value in the meter: no new audio, no gain change. Nor while bypassed.
    const auto audio = proc.postAnalyzer.getHistoryPosition();
    sinceAudio = audio != lastAudio ? 0.0 : sinceAudio + dt;
    lastAudio = audio;
    const bool working = sinceAudio < 0.25 && proc.apvts.getRawParameterValue (ids::bypass)->load() < 0.5f;
    const float target = working ? proc.getEngine().meters[(size_t) band].gainChangeDb.load (std::memory_order_relaxed) : 0.0f;
    live += (target - live) * (1.0f - std::exp ((float) -dt / (std::abs (target) > std::abs (live) ? 0.012f : 0.09f)));
    if (std::abs (live) < 0.005f && std::abs (target) < 0.005f) live = 0.0f;

    // tick i lights at i / 72 of the scale; none at rest
    const float scaled = juce::jlimit (0.0f, 1.0f, std::abs (live) / fullScaleDb) * (float) (numTicks - 1);
    const float now = std::abs (live) < 0.02f ? 0.0f : juce::jmin ((float) numTicks, scaled + juce::jmin (1.0f, scaled));
    if (std::abs (now - lit) > 0.04f || (now <= 0.0f && lit > 0.0f))
    {
        repaint (tickArea ((int) std::floor (juce::jmin (lit, now)), (int) std::ceil (juce::jmax (lit, now))));
        lit = now;
    }

    // the number changes 12 times a second at most, so it can be read
    sinceText += dt;
    if (sinceText < 1.0 / 12.0) return;
    const bool up = turnsUp (juce::roundToInt (proc.apvts.getRawParameterValue (ids::band (band, "mode"))->load()));
    const auto amount = juce::String (std::abs (live), 1);
    const auto text = up ? "Gain " + juce::String (amount == "0.0" ? "" : "+") + amount : "GR " + amount;
    if (text == liveText) return;
    sinceText = 0.0;
    liveText = text;
    repaint (liveTextArea());
}

void ThresholdDial::renderBase (float scale)
{
    baseScale = scale;
    const int px = juce::roundToInt ((float) size * scale);
    base = juce::Image (juce::Image::ARGB, px, px, true);
    juce::Graphics g (base);
    g.addTransform (juce::AffineTransform::scale (scale));

    const auto c = middle();
    const auto disc = juce::Rectangle<float> (2.0f * outerRadius, 2.0f * outerRadius).withCentre (c);
    juce::Path outline;
    outline.addEllipse (disc);
    juce::DropShadow (juce::Colours::black.withAlpha (0.6f), 22, { 0, 8 }).drawForPath (g, outline);
    g.setColour (style::dialWell());
    g.fillEllipse (disc);
    g.setColour (juce::Colours::white.withAlpha (0.14f));
    g.drawEllipse (disc, 0.8f);

    juce::Path ticks;
    for (int i = 0; i < numTicks; ++i) addTick (ticks, i);
    g.setColour (style::dialTick());
    g.strokePath (ticks, roundStroke (1.6f));
    style::paintKnobFace (g, c, 49.6f);
}

void ThresholdDial::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto c = middle();
    const bool typing = getNumChildComponents() != 0, showsValue = isShowingValue();
    face.draw (g, *this, getLocalBounds(), { shown, showsValue, typing, ink.colour.getARGB() }, [&] (juce::Graphics& p)
    {
        const float scale = juce::jmax (1.0f, p.getInternalContext().getPhysicalPixelScaleFactor());
        if (base.isNull() || std::abs (scale - baseScale) > 0.01f) renderBase (scale);
        p.drawImage (base, getLocalBounds().toFloat());
        if (showsValue)
        {
            p.setColour (juce::Colours::white.withAlpha (0.03f));
            p.fillEllipse (juce::Rectangle<float> (98.0f, 98.0f).withCentre (c));
        }
        const float angle = style::knobAngle (shown);
        p.setColour (ink.colour);
        style::strokeArc (p, c, 42.66f, -style::knobTravel, angle, 3.27f);
        juce::Path mark;
        style::addRadial (mark, c, angle, 39.2f, 46.6f);
        p.setColour (t.silkMark);
        p.strokePath (mark, roundStroke (2.08f));
        if (typing) return;
        p.setColour (t.text);
        style::textOn (p, getParameter().getText (shown, 32).upToFirstOccurrenceOf (" ", false, false), st::fonts::semibold (26.4f), c.x, c.y + 4.5f);
        p.setColour (t.textDim);
        style::textOn (p, "dB", st::fonts::medium (10.8f), c.x, c.y + 18.9f);
    });

    // the live part: the lit ticks around the face, and the number
    if (const int whole = juce::jmin (numTicks, (int) lit); lit > 0.0f)
    {
        juce::Path on, next;
        for (int i = 0; i < whole; ++i) addTick (on, i);
        g.setColour (ink.colour);
        g.strokePath (on, roundStroke (1.6f));
        if (whole < numTicks)
        {
            addTick (next, whole);
            g.setColour (ink.colour.withMultipliedAlpha (lit - (float) whole));
            g.strokePath (next, roundStroke (1.6f));
        }
    }

    number.draw (g, *this, liveTextArea(), { liveText, ink.colour.getARGB() }, [&] (juce::Graphics& p)
    {
        p.setColour (ink.colour);
        style::textOn (p, liveText, st::fonts::semibold (11.6f), c.x, c.y + 51.2f);
    });
}

//==============================================================================
PanelMenu::PanelMenu (juce::RangedAudioParameter& p, juce::UndoManager* um, const BandInk& i) : st::Dropdown (p, um), ink (i) {}

int PanelMenu::getChoice() const { return juce::roundToInt (param.convertFrom0to1 (getNormalised())); }

void PanelMenu::place (juce::Rectangle<float> r, float w)
{
    narrowest = r.getWidth();
    widest = juce::jmax (w, narrowest);
    if (width.current <= 0.0f) width.snap (narrowest);
    const auto now = placeFace (*this, r.withWidth (widest)).withWidth (juce::jlimit (narrowest, widest, width.current));
    if (now != face) repaint();      // it can move by less than a pixel, which leaves the component where it is
    face = now;
}

float PanelMenu::neededWidth() const
{
    return juce::jlimit (narrowest, widest, 9.6f + st::fonts::stringWidth (labelFont(), text) + 20.8f);
}

void PanelMenu::finishMotion()
{
    text = getText();
    fade.snap (1.0f);
    width.snap (neededWidth());
    face.setWidth (width.current);
    repaint();
}

void PanelMenu::ease (double dt)
{
    if (const auto now = getText(); now != text)
    {
        previous = text;
        text = now;
        fade.snap (0.0f);
        fade.setTarget (1.0f);
        width.setTarget (neededWidth());
    }
    if (fade.current < 1.0f || ! juce::exactlyEqual (width.current, width.target))
    {
        fade.tick (dt, textSpeed);
        width.tick (dt, textSpeed);
        face.setWidth (width.current);
        repaint();
    }
}

void PanelMenu::typeOver (const juce::String& before, std::function<void (const juce::String&)> apply)
{
    valueEntry.open (*this, face.getSmallestIntegerContainer().reduced (6, 1), before, std::move (apply));
}

void PanelMenu::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool over = isMouseOver (true);
    style::paintTab (g, face, ink.colour, 0.0f, over ? 1.0f : 0.0f);
    st::paint::menuArrow (g, { face.getRight() - 12.0f, face.getCentreY() + 0.3f }, over ? t.text : t.textDim, 7.2f);
    if (sign) sign (g, { face.getX() + 13.6f, face.getCentreY() }, getChoice(), ink.colour);
    const float x = face.getX() + (sign ? 24.8f : 9.6f), baseline = face.getY() + 14.0f;
    if (fade.current < 1.0f)
    {
        g.setColour (t.text.withMultipliedAlpha (1.0f - fade.current));
        style::textAt (g, previous, labelFont(), x, baseline);
    }
    g.setColour (t.text.withMultipliedAlpha (fade.current));
    style::textAt (g, text, labelFont(), x, baseline);
}

//==============================================================================
PanelSwitch::PanelSwitch (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& text, const BandInk& i)
    : st::ToggleChip (p, um, text), caption (text), ink (i)
{
}

void PanelSwitch::place (juce::Rectangle<float> r) { face = placeFace (*this, r); }

void PanelSwitch::ease (double dt)
{
    lit.setTarget (isOn() ? 1.0f : 0.0f);
    if (juce::exactlyEqual (lit.current, lit.target)) return;
    lit.tick (dt, textSpeed);
    repaint();
}

void PanelSwitch::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool over = isMouseOver();
    style::paintTab (g, face, ink.colour, lit.current, over ? 1.0f : 0.0f);
    const auto quiet = over ? t.text : t.silkInkQuiet;
    if (caption.isEmpty())
    {
        st::icons::draw (g, st::icons::Icon::power, face.withSizeKeepingCentre (13.4f, 13.4f).translated (0.0f, -0.2f),
                         quiet.interpolatedWith (ink.colour, lit.current), 1.6f);
        return;
    }
    g.setColour (quiet.interpolatedWith (ink.colour.interpolatedWith (juce::Colours::white, 0.45f), lit.current));
    style::textOn (g, caption, labelFont(), face.getCentreX(), face.getY() + 14.0f);
}

//==============================================================================
void BandPanel::Sheet::paint (juce::Graphics& g)
{
    // the glass behind is neutral: a breath of the band's colour
    g.setColour (ink.colour.withMultipliedAlpha (0.05f));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), glassRadius);
}

BandPanel::CloseButton::CloseButton() : juce::Button ("Close")
{
    setTooltip ("Close the panel (Esc)");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void BandPanel::CloseButton::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto& t = st::Theme::get();
    const auto c = getLocalBounds().toFloat().getCentre();
    constexpr float d = 2.88f;
    juce::Path p;
    p.startNewSubPath (c.translated (-d, -d));
    p.lineTo (c.translated (d, d));
    p.startNewSubPath (c.translated (d, -d));
    p.lineTo (c.translated (-d, d));
    g.setColour (over ? t.text : t.silkInkQuiet);
    g.strokePath (p, roundStroke (1.2f));
}

/** Two rings: the channels. What the band works on is bright (mid = the lens they share, side = the rest). */
static void paintChannels (juce::Graphics& g, juce::Point<float> c, int index, juce::Colour colour)
{
    const auto ring = [c] (float dx) { return juce::Rectangle<float> (5.9f, 5.9f).withCentre (c.translated (dx, 0.0f)); };
    const auto l = ring (-1.35f), r = ring (1.35f);
    const auto ch = (Channels) index;
    const auto quiet = colour.withMultipliedAlpha (0.45f);
    if (ch == Channels::mid || ch == Channels::side)
    {
        juce::Path area;
        area.addEllipse (ch == Channels::mid ? l : l.getUnion (r).expanded (1.0f));
        juce::Graphics::ScopedSaveState s (g);
        g.setColour (colour.withMultipliedAlpha (0.8f));
        if (ch == Channels::mid)
        {
            g.reduceClipRegion (area);
            g.fillEllipse (r);
        }
        else
        {
            juce::Path both;                // even-odd: the lens stays empty
            both.addEllipse (l);
            both.addEllipse (r);
            both.setUsingNonZeroWinding (false);
            g.fillPath (both);
        }
    }
    g.setColour (ch == Channels::right || ch == Channels::mid ? quiet : colour);
    g.drawEllipse (l, 1.2f);
    g.setColour (ch == Channels::left || ch == Channels::mid ? quiet : colour);
    g.drawEllipse (r, 1.2f);
}

//==============================================================================
BandPanel::BandPanel (StMbProcessor& p) : proc (p)
{
    ink.colour = inkFrom = inkTo = bandColour (0);
    setInterceptsMouseClicks (false, true);   // around the glass the display gets the mouse
    addAndMakeVisible (sheet);
    sheet.addAndMakeVisible (closeButton);
    closeButton.setBounds (juce::Rectangle<int> (24, 22).withCentre ({ 727, 20 }));
    closeButton.onClick = [this] { if (onClose) onClose(); };
    setVisible (false);
}

juce::Colour BandPanel::targetInk() const
{
    // a band that is switched off loses its colour, not its controls
    const bool off = proc.apvts.getRawParameterValue (ids::band (band, "bypass"))->load() >= 0.5f;
    const auto c = bandColour (band);
    return off ? c.interpolatedWith (st::Theme::get().silkInkQuiet, 0.75f).withMultipliedBrightness (0.72f) : c;
}

void BandPanel::build()
{
    auto* um = &proc.undoManager;
    auto old = std::move (controls);
    auto oldDial = std::move (dial);
    controls = {};

    auto add = [this] (juce::Component& c, const char* tip)
    {
        dynamic_cast<juce::SettableTooltipClient&> (c).setTooltip (tip);
        sheet.addAndMakeVisible (c);
    };
    auto toggle = [&] (std::unique_ptr<PanelSwitch>& s, const std::unique_ptr<PanelSwitch>& before, const char* suffix, const char* text, const char* tip)
    {
        s = std::make_unique<PanelSwitch> (param (suffix), um, text, ink);
        if (before != nullptr) s->carryFrom (*before);
        add (*s, tip);
    };
    toggle (controls.power, old.power, "bypass", "", "Band on / off");
    controls.power->setInverted (true);
    toggle (controls.autoRelease, old.autoRelease, "auto_release", "Auto", "Release that follows the sound: short peaks recover fast, long ones slowly");
    toggle (controls.solo, old.solo, "solo", "S", "Solo: hear this band alone");
    toggle (controls.mute, old.mute, "mute", "M", "Mute this band");

    auto menu = [&] (std::unique_ptr<PanelMenu>& m, const std::unique_ptr<PanelMenu>& before, const char* suffix, const char* tip)
    {
        m = std::make_unique<PanelMenu> (param (suffix), um, ink);
        if (before != nullptr) m->carryFrom (*before);
        add (*m, tip);
    };
    menu (controls.mode, old.mode, "mode",
          "Compress turns down what is above the threshold, Expand what is below it. Compress Up lifts what is below, Expand Up what is above.");
    menu (controls.channels, old.channels, "chan", "The channels this band works on");
    controls.channels->sign = paintChannels;
    menu (controls.source, old.source, "sc_source", "What the band listens to: its own range, any other range, or the side chain");
    controls.source->textFor = [] (int i)
    {
        static const juce::StringArray texts { "Listens to: Band", "Listens to: Custom", "Side Chain", "Side Chain, Custom" };
        return texts[i];
    };
    controls.source->buildMenu = [this] (int current) { return sourceMenu (current); };

    auto knob = [&] (const char* suffix, const char* label, const char* tip)
    {
        auto k = std::make_unique<PanelKnob> (param (suffix), um, label, ink, juce::String (suffix) == "gain");
        add (*k, tip);
        controls.knobs.push_back (std::move (k));
        return controls.knobs.back().get();
    };
    knob ("range", "Range", "The most the band may change the level");
    knob ("ratio", "Ratio", "How strongly the level is changed past the threshold");
    knob ("knee", "Knee", "Width of the soft transition around the threshold");
    knob ("link", "Link", "Stereo link: 100% = the same gain change for both channels")->getResetValue = [] { return limits::newBandLink; };      // as in a new band
    knob ("attack", "Attack", "How fast the gain change starts. Longer lets more of each hit through.");
    knob ("release", "Release", "How fast the level comes back")->setLowerRange (&param ("release_fast"));
    knob ("lookahead", "Lookahead", "Delays the sound so the band sees peaks coming (adds latency)");
    knob ("gain", "Gain", "Gain of the band after its dynamics (also the band's handle in the display)");
    for (size_t i = 0; i < old.knobs.size(); ++i) controls.knobs[i]->setShown (old.knobs[i]->getShown());

    dial = std::make_unique<ThresholdDial> (proc, band, ink);
    if (oldDial != nullptr)
    {
        dial->setShown (oldDial->getShown());
        dial->carryFrom (*oldDial);
    }
    addAndMakeVisible (*dial);
    layoutControls();
}

void BandPanel::layoutControls()
{
    // the drawing's places, seen from the corner of the glass
    const auto window = getWindowBounds();
    const auto glass = getGlassBounds();
    sheet.setBounds (glass - window.getPosition());
    dial->setBounds (glass.getCentreX() - ThresholdDial::size / 2 - window.getX(), 0, ThresholdDial::size, ThresholdDial::size);

    const float left = (float) glass.getX();
    auto tab = [left] (auto& c, float x, float width) { c.place ({ x - left, 9.8f, width, 20.8f }); };
    controls.source->place ({ 656.0f - left, 9.8f, 113.6f, 20.8f }, 138.0f);
    tab (*controls.power, 161.6f, 27.2f);
    controls.mode->place ({ 195.2f - left, 9.8f, 89.6f, 20.8f }, 104.0f);
    placeChannels();
    tab (*controls.autoRelease, 601.6f, 44.8f);
    tab (*controls.solo, 804.8f, 25.6f);
    tab (*controls.mute, 836.8f, 25.6f);

    for (size_t i = 0; i < controls.knobs.size(); ++i)
    {
        const float x = i < 4 ? 188.8f + 73.6f * (float) i : 624.0f + 76.8f * (float) (i - 4);
        controls.knobs[i]->place (x - left, 68.2f, 64);
    }
}

void BandPanel::placeChannels()
{
    // makes room when the mode's tab grows ("Compress Up")
    controls.channels->place ({ 201.6f + controls.mode->getShownWidth() - (float) getGlassBounds().getX(), 9.8f, 76.8f, 20.8f });
}

void BandPanel::setBand (int b)
{
    if (b < 0)
    {
        open = false;
        setInterceptsMouseClicks (false, false);
        return;
    }
    const bool hidden = fade.current < 0.02f;
    if (b != band || dial == nullptr)
    {
        band = b;
        build();
        inkFrom = ink.colour;
        inkTo = targetInk();
        inkFade.snap (0.0f);
        inkFade.setTarget (1.0f);
    }
    open = true;
    setInterceptsMouseClicks (false, true);
    setVisible (true);
    if (hidden)   // nothing to glide from: it comes up as it is
    {
        const float f = fade.current;
        finishMotion();
        fade.snap (f);
        fade.setTarget (1.0f);
        setAlpha (f);
        moving = true;
    }
}

void BandPanel::finishMotion()
{
    moving = false;
    fade.snap (open ? 1.0f : 0.0f);
    setAlpha (fade.current);
    setVisible (open);
    if (dial == nullptr) return;
    ink.colour = inkFrom = inkTo = targetInk();
    inkFade.snap (1.0f);
    dial->finishMotion();
    for (auto& k : controls.knobs) k->finishMotion();
    for (auto* m : { controls.mode.get(), controls.channels.get(), controls.source.get() }) m->finishMotion();
    placeChannels();
    for (auto* s : { controls.power.get(), controls.autoRelease.get(), controls.solo.get(), controls.mute.get() }) s->finishMotion();
    sheet.repaint();
}

void BandPanel::tick (double dt)
{
    if (dial == nullptr || (! open && ! isVisible())) return;

    moving = false;
    fade.setTarget (open ? 1.0f : 0.0f);
    if (! juce::exactlyEqual (fade.current, fade.target))
    {
        moving = true;
        fade.tick (dt, openSpeed);
        if (std::abs (fade.target - fade.current) < 0.004f) fade.snap (fade.target);
        setAlpha (fade.current);
        if (fade.current <= 0.0f) setVisible (false);
    }
    if (! open) return;   // what leaves keeps its last look (its band may be gone already)

    if (const auto target = targetInk(); target != inkTo)
    {
        inkFrom = ink.colour;
        inkTo = target;
        inkFade.snap (0.0f);
        inkFade.setTarget (1.0f);
    }
    if (inkFade.current < 1.0f)
    {
        moving = true;
        if (! inkFade.tick (dt, inkSpeed) || inkFade.current > 0.996f) inkFade.snap (1.0f);
        ink.colour = inkFrom.interpolatedWith (inkTo, inkFade.current);
        sheet.repaint();
        dial->repaint();
    }
    for (auto& k : controls.knobs) k->ease (dt);
    const float modeWidth = controls.mode->getShownWidth();
    for (auto* m : { controls.mode.get(), controls.channels.get(), controls.source.get() }) m->ease (dt);
    if (! juce::exactlyEqual (modeWidth, controls.mode->getShownWidth())) placeChannels();
    for (auto* s : { controls.power.get(), controls.autoRelease.get(), controls.solo.get(), controls.mute.get() }) s->ease (dt);
    dial->ease (dt);
    dial->tick (dt);
}

void BandPanel::typeGain()
{
    if (auto* k = getKnob ("gain")) k->showTextEntry();
}

st::ParameterControl* BandPanel::getControl (const juce::String& suffix) const
{
    if (dial == nullptr) return nullptr;
    const auto id = ids::band (band, suffix);
    std::vector<st::ParameterControl*> all { dial.get(), controls.power.get(), controls.autoRelease.get(), controls.solo.get(), controls.mute.get(),
                                             controls.mode.get(), controls.channels.get(), controls.source.get() };
    for (auto& k : controls.knobs) all.push_back (k.get());
    for (auto* c : all)
        if (c->getParameter().getParameterID() == id) return c;
    return nullptr;
}

//==============================================================================
juce::PopupMenu BandPanel::sourceMenu (int current)
{
    juce::PopupMenu m;
    const auto names = getSourceNames();
    const auto isCustom = [] (int i) { return i == (int) Source::custom || i == (int) Source::sidechainCustom; };
    for (int i = 0; i < names.size(); ++i)
    {
        juce::PopupMenu::Item item (names[i]);
        item.setID (i + 1).setTicked (i == current);
        if (isCustom (i) && ! isCustom (current))
            item.setAction ([safe = juce::Component::SafePointer<BandPanel> (this), b = band] { if (safe != nullptr && safe->band == b) safe->startRange(); });
        m.addItem (std::move (item));
    }
    if (isCustom (current))
    {
        m.addSeparator();
        for (const bool low : { true, false })
            m.addItem ((low ? "From " : "To ") + param (low ? "sc_low" : "sc_high").getCurrentValueAsText() + "...",
                       [safe = juce::Component::SafePointer<BandPanel> (this), low, b = band] { if (safe != nullptr && safe->band == b) safe->chooseRange (low); });
    }
    return m;
}

void BandPanel::startRange()
{
    // a range nobody has set yet starts as the band's own, so switching over changes nothing by itself
    auto& lo = param ("sc_low");
    auto& hi = param ("sc_high");
    if (! juce::exactlyEqual (lo.getValue(), lo.getDefaultValue()) || ! juce::exactlyEqual (hi.getValue(), hi.getDefaultValue())) return;
    const auto own = proc.getBandSettings (band);
    setPlain (lo, own.lowHz);
    setPlain (hi, own.highHz);
}

void BandPanel::setPlain (juce::RangedAudioParameter& prm, float plain)
{
    juce::ParameterAttachment edit (prm, [] (float) {}, &proc.undoManager);
    edit.setValueAsCompleteGesture (plain);
}

void BandPanel::chooseRange (bool low)
{
    if (! open) return;
    controls.source->typeOver (param (low ? "sc_low" : "sc_high").getCurrentValueAsText(), [this, low, b = band] (const juce::String& typed)
    {
        const auto own = proc.getBandSettings (b);
        auto& prm = proc.param (ids::band (b, low ? "sc_low" : "sc_high"));
        const float hz = prm.getNormalisableRange().snapToLegalValue (st::params::parseHz (typed));
        setPlain (prm, low ? juce::jmin (hz, own.scHighHz / limits::minWidth) : juce::jmax (hz, own.scLowHz * limits::minWidth));
    });
}

//==============================================================================
namespace
{
    constexpr float footerBaseline = 24.8f;
    constexpr float footerDividers[] = { 134.4f, 275.2f, 426.4f, 588.8f, 873.6f, 942.4f };
    juce::Font footerCaption() { return st::fonts::medium (14.0f); }
    juce::Font footerValue() { return st::fonts::semibold (14.0f); }
    constexpr float footerInset = 8.0f;   // room around a text that still takes the mouse

    float captionWidth (const juce::String& caption)
    {
        return caption.isEmpty() ? 0.0f : st::fonts::stringWidth (footerCaption(), caption) + 5.6f;
    }

    void paintFooterText (juce::Graphics& g, const juce::String& caption, const juce::String& value, bool arrow, bool over)
    {
        const auto& t = st::Theme::get();
        g.setColour (t.textFaint.interpolatedWith (t.text, over ? 0.25f : 0.0f));
        style::textAt (g, caption, footerCaption(), footerInset, footerBaseline - 1.0f);
        const float x = footerInset + captionWidth (caption);
        g.setColour (t.text);
        style::textAt (g, value, footerValue(), x, footerBaseline - 1.0f);
        if (arrow)
            st::paint::menuArrow (g, { x + st::fonts::stringWidth (footerValue(), value) + 9.4f, 20.3f }, over ? t.text : t.textDim, 7.6f);
    }
}

void FooterBar::Menu::paint (juce::Graphics& g) { paintFooterText (g, caption, param.getCurrentValueAsText(), true, isMouseOver()); }
void FooterBar::AnalyzerButton::paintButton (juce::Graphics& g, bool over, bool) { paintFooterText (g, "Analyzer", value, true, over); }
void FooterBar::Number::paint (juce::Graphics& g)
{
    paintFooterText (g, caption, valueEntry.isOpen() ? juce::String() : param.getCurrentValueAsText(), false, isMouseOverOrDragging());
}

void FooterBar::Number::childBoundsChanged (juce::Component* child)
{
    // the text field stands where the value was
    const auto place = juce::Rectangle<int> (juce::roundToInt (footerInset + captionWidth (caption)) - 5, 8, 62, 22);
    if (child != nullptr && child->getBounds() != place) child->setBounds (place);
}

FooterBar::LightSwitch::LightSwitch (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& text) : st::ToggleChip (p, um, text), name (text)
{
    setFlatStyle (true);
}

void FooterBar::LightSwitch::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float w = st::fonts::stringWidth (footerValue(), name), x = (float) getWidth() * 0.5f;
    if (isOn())
    {
        g.setColour (t.accent);
        g.fillEllipse (juce::Rectangle<float> (4.8f, 4.8f).withCentre ({ x - w * 0.5f - 9.0f, 18.8f }));
    }
    g.setColour (isOn() ? t.accent.interpolatedWith (juce::Colours::white, 0.45f) : isMouseOver() ? t.text : t.silkInkQuiet);
    style::textOn (g, name, footerValue(), x, footerBaseline - 1.0f);
}

//==============================================================================
FooterBar::FooterBar (StMbProcessor& p)
    : proc (p),
      phase (p.param (ids::phase), &p.undoManager, {}),
      slope (p.param (ids::slope), &p.undoManager, "Slope"),
      quality (p.param (ids::quality), &p.undoManager, "Oversampling"),
      input (p.param (ids::inputGain), &p.undoManager, "In"),
      mix (p.param (ids::mix), &p.undoManager, "Mix"),
      output (p.param (ids::outputGain), &p.undoManager, "Out"),
      delta (p.param (ids::delta), &p.undoManager, "Delta"),
      bypass (p.param (ids::bypass), &p.undoManager, "Bypass")
{
    phase.setTooltip ("Zero Latency, or Linear Phase: no phase shift at the band edges, with latency");
    phase.buildMenu = [this] (int current) { return phaseMenu (current); };
    slope.setTooltip ("How steep the edges of the bands are");
    quality.setTooltip ("Oversampling: cleaner with very fast attack and release, more CPU");
    analyzer.setTooltip ("What the spectrum shows: before the bands, after them, or both");
    analyzer.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    analyzer.onClick = [this] { st::showMenu (analyzerMenu(), &analyzer); };
    input.setTooltip ("Input gain");
    mix.setTooltip ("Blend of the untouched and the processed sound (latency aligned)");
    output.setTooltip ("Output gain");
    delta.setPressAndHold (true);
    delta.setTooltip ("Delta: hear only what the bands' dynamics take away or add, without Gain and Out. Click to switch it, or press and hold to listen until you let go.");
    bypass.setTooltip ("Bypass (latency compensated)");
    for (auto* c : getControls()) addAndMakeVisible (c);
    setAnalyzerMode (analyzerMode);
}

juce::Array<juce::Component*> FooterBar::getControls() { return { &phase, &slope, &quality, &analyzer, &input, &mix, &output, &delta, &bypass }; }

void FooterBar::setAnalyzerMode (int m)
{
    analyzerMode = juce::jlimit (0, getAnalyzerNames().size() - 1, m);
    analyzer.value = getAnalyzerNames()[analyzerMode];
    analyzer.repaint();
}

juce::PopupMenu FooterBar::phaseMenu (int current) const
{
    const double fs = proc.getSampleRateOrDefault();
    const auto ms = [fs] (int samples) { return juce::String (1000.0 * samples / fs, 1) + " ms"; };
    const auto settings = proc.getEngineSettings();
    const int os = proc.getEngine().getQuality();
    juce::PopupMenu m;
    const auto names = getPhaseNames();
    for (int i = 0; i < names.size(); ++i)
        m.addItem (i + 1, names[i] + "  (" + ms (proc.getEngine().latencyFor ((Phase) i, os, settings)) + ")", true, i == current);
    m.addSeparator();
    m.addItem ("Latency now: " + ms (proc.getLatencySamples()), false, false, [] {});
    return m;
}

juce::PopupMenu FooterBar::analyzerMenu()
{
    juce::PopupMenu m;
    const auto names = getAnalyzerNames();
    for (int i = 0; i < names.size(); ++i)
        m.addItem (names[i], true, i == analyzerMode, [safe = juce::Component::SafePointer<FooterBar> (this), i]
        {
            if (safe == nullptr) return;
            safe->setAnalyzerMode (i);
            if (safe->onAnalyzerMode) safe->onAnalyzerMode (i);
        });
    return m;
}

void FooterBar::paint (juce::Graphics& g)
{
    for (float x : footerDividers)
        st::paint::fadedLine (g, { x, 11.2f }, { x, 30.4f }, juce::Colours::white.withAlpha (0.09f), 0.8f, 0.2f);
}

void FooterBar::resized()
{
    // x = where the text starts in the drawing
    auto at = [this] (juce::Component& c, float x, int width) { c.setBounds (juce::roundToInt (x - footerInset), 1, width, getHeight() - 1); };
    at (phase, 32.0f, 108);
    at (slope, 153.6f, 126);
    at (quality, 294.4f, 136);
    at (analyzer, 446.4f, 144);
    at (input, 608.8f, 88);
    at (mix, 698.4f, 88);
    at (output, 788.0f, 84);
    delta.setBounds (876, 1, 66, getHeight() - 1);
    bypass.setBounds (944, 1, 90, getHeight() - 1);
}

} // namespace stmb
