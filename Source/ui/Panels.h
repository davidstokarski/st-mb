#pragma once
#include "Style.h"
#include "../PluginProcessor.h"

namespace stmb
{

/** The colour the panel's controls are painted with. One object for all of them, so it can glide from one band's colour
    to the next. */
struct BandInk { juce::Colour colour; };

//==============================================================================
/** st::Knob with every gesture of the family, whose drawn value follows the parameter softly. Only a drag is drawn
    directly: the arc stays under the hand. */
class EasedKnob : public st::Knob
{
public:
    EasedKnob (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& label, const BandInk&);

    /** Advances the drawn value. Repaints while it moves. */
    void ease (double dt);
    /** What is drawn now (0..1): handed on to the knob that takes this one's place when the band changes. */
    float getShown() const noexcept { return shown; }
    void setShown (float normalised) { shown = normalised; repaint(); }
    void finishMotion() { setShown (getDialPosition()); }

    void mouseDrag (const juce::MouseEvent&) override;

protected:
    const BandInk& ink;
    float shown = 0.0f;
};

/** A knob on the glass: a dark face in a thin open outline with a value arc in the band's colour (a dot at the
    minimum). The caption turns into the value while the knob is hovered or dragged. */
class PanelKnob : public EasedKnob
{
public:
    PanelKnob (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& label, const BandInk&, bool arcFromCentre);
    static constexpr float radius = 20.0f;
    /** Puts the middle of the face here (parent coordinates); the caption follows below. */
    void place (float centreX, float centreY, int width);
    void paint (juce::Graphics&) override;

private:
    const juce::String caption;
    const bool fromCentre;
    juce::Point<float> centre;
    static constexpr int captionHeight = 20;      // where st::Knob opens its text field
    static constexpr float captionBaseline = 40.8f;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelKnob)
};

/** The large Threshold dial that stands out of the glass, with the value written in the middle. The 73 ticks around it
    are a meter (0..18 dB) lit by the live gain change of the band, which is also written in the open bottom: "GR 5.6"
    when the band turns down, "Gain +5.6" when it lifts. Only the ticks and the text that change are repainted. */
class ThresholdDial : public EasedKnob
{
public:
    ThresholdDial (StMbProcessor&, int band, const BandInk&);
    static constexpr int size = 200;
    static constexpr float centreY = 106.8f, outerRadius = 70.4f;

    /** The live part: ticks and gain text. */
    void tick (double dt);
    /** Takes over the moving meter of the dial it replaces, so that does not jump either. */
    void carryFrom (const ThresholdDial&);
    juce::String getLiveText() const { return liveText; }
    float getLitTicks() const noexcept { return lit; }

    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
    void childBoundsChanged (juce::Component*) override;

private:
    StMbProcessor& proc;
    const int band;
    static constexpr int numTicks = 73;
    static constexpr float fullScaleDb = 18.0f;
    float live = 0.0f;                 // dB, with ballistics
    float lit = 0.0f;                  // ticks lit, with a fraction for the one that is fading in
    juce::String liveText;
    double sinceText = 1.0, sinceAudio = 1.0;
    uint32_t lastAudio = 0;
    juce::Image base;                  // shadow, disc, unlit ticks and face for one pixel scale
    float baseScale = 0.0f;

    // what stands still while the ticks move: the face with its value, and the live number between two changes
    struct Face { float value; bool showsValue, typing; juce::uint32 ink; bool operator== (const Face& f) const { return std::tie (value, showsValue, typing, ink) == std::tie (f.value, f.showsValue, f.typing, f.ink); } };
    st::StillPicture<Face> face;
    st::StillPicture<std::pair<juce::String, juce::uint32>> number;

    juce::Point<float> middle() const { return { (float) size * 0.5f, centreY }; }
    void renderBase (float scale);
    void addTick (juce::Path&, int index) const;
    juce::Rectangle<int> tickArea (int first, int last) const;
    static juce::Rectangle<int> liveTextArea() { return juce::Rectangle<int> (80, 20).withCentre ({ size / 2, juce::roundToInt (centreY + 47.0f) }); }
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThresholdDial)
};

//==============================================================================
/** A menu on a lifted tab: [glyph] text, triangle. A new text fades in over the old one. */
class PanelMenu : public st::Dropdown
{
public:
    PanelMenu (juce::RangedAudioParameter&, juce::UndoManager*, const BandInk&);
    /** The text on the tab for a choice (default: the choice's name). */
    std::function<juce::String (int index)> textFor;
    /** Draws a small sign before the text (14 px square). */
    std::function<void (juce::Graphics&, juce::Point<float> centre, int index, juce::Colour)> sign;

    /** `widest` > 0: the tab grows softly up to this width when a text needs the room. */
    void place (juce::Rectangle<float> face, float widest = 0.0f);
    bool hitTest (int x, int y) override { return face.expanded (0.5f).contains ((float) x, (float) y); }
    void ease (double dt);
    void carryFrom (const PanelMenu& m) { text = m.text; previous = m.previous; fade = m.fade; width = m.width; }
    void finishMotion();
    float getShownWidth() const noexcept { return width.current; }
    int getChoice() const;
    juce::String getText() const { return textFor ? textFor (getChoice()) : param.getCurrentValueAsText(); }
    /** Types another value in a field over the tab (the listening range). */
    void typeOver (const juce::String& before, std::function<void (const juce::String&)> apply);

    void paint (juce::Graphics&) override;

private:
    const BandInk& ink;
    juce::Rectangle<float> face;
    float narrowest = 0.0f, widest = 0.0f;
    juce::String text, previous;
    st::Animated fade { 1.0f, 1.0f }, width;
    float neededWidth() const;
};

/** A small switch on a lifted tab that lights up in the band's colour. */
class PanelSwitch : public st::ToggleChip
{
public:
    PanelSwitch (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& text, const BandInk&);
    void place (juce::Rectangle<float> face);
    void ease (double dt);
    void carryFrom (const PanelSwitch& s) { lit = s.lit; }
    void finishMotion() { lit.snap (isOn() ? 1.0f : 0.0f); repaint(); }
    void paint (juce::Graphics&) override;

private:
    const juce::String caption;      // empty = the power sign
    const BandInk& ink;
    juce::Rectangle<float> face;
    st::Animated lit;
};

//==============================================================================
/** The controls of the selected band, on the glass at the bottom of the window (the glass itself is an st::FrostPane of
    the editor; see getOpenness / getSlide). Selecting another band rebuilds the controls for its parameters; colour,
    arcs, texts and the meter glide over from the ones before. */
class BandPanel : public juce::Component
{
public:
    explicit BandPanel (StMbProcessor&);

    /** Where the glass lies and where this component goes, in the window. */
    static juce::Rectangle<int> getGlassBounds() { return { 149, 515, 742, 123 }; }
    static juce::Rectangle<int> getWindowBounds() { return { 125, 450, 790, 200 }; }
    static constexpr float glassRadius = 16.0f;

    /** The band to show, -1 = none (the panel fades and slides away). */
    void setBand (int band);
    /** The band on the panel, also while it is closing. */
    int getBand() const noexcept { return band; }
    bool isOpen() const noexcept { return open; }
    float getOpenness() const noexcept { return fade.current; }
    /** How far the panel (and its glass) sits below its place while it comes and goes. */
    int getSlide() const noexcept { return juce::roundToInt ((1.0f - fade.current) * 12.0f); }
    /** True while anything glides (the glass behind should follow). */
    bool isMoving() const noexcept { return moving; }
    /** Ends every motion now (a window that opens shows its state at once). */
    void finishMotion();

    void tick (double dt);

    /** The close button. */
    std::function<void()> onClose;
    /** Opens the text field of the Gain knob. */
    void typeGain();

    /** Controls by parameter suffix (ids::bandSuffixes), or nullptr. */
    st::ParameterControl* getControl (const juce::String& suffix) const;
    EasedKnob* getKnob (const juce::String& suffix) const { return dynamic_cast<EasedKnob*> (getControl (suffix)); }
    ThresholdDial* getDial() const noexcept { return dial.get(); }
    juce::Button& getCloseButton() noexcept { return closeButton; }
    juce::Colour getColour() const noexcept { return ink.colour; }

private:
    /** Everything on the glass except the dial, cached as an image: the live dial next to it never redraws it. */
    struct Sheet : public juce::Component
    {
        explicit Sheet (const BandInk& i) : ink (i) { setBufferedToImage (true); }
        const BandInk& ink;
        void paint (juce::Graphics&) override;
    };
    struct CloseButton : public juce::Button
    {
        CloseButton();
        void paintButton (juce::Graphics&, bool over, bool down) override;
    };

    struct Controls
    {
        std::unique_ptr<PanelSwitch> power, autoRelease, solo, mute;
        std::unique_ptr<PanelMenu> mode, channels, source;
        std::vector<std::unique_ptr<PanelKnob>> knobs;
    };

    StMbProcessor& proc;
    BandInk ink;
    juce::Colour inkFrom, inkTo;
    st::Animated inkFade { 1.0f, 1.0f };
    Sheet sheet { ink };
    Controls controls;
    std::unique_ptr<ThresholdDial> dial;
    CloseButton closeButton;
    int band = -1;
    bool open = false, moving = false;
    st::Animated fade;

    juce::RangedAudioParameter& param (const char* suffix) const { return proc.param (ids::band (band, suffix)); }
    juce::Colour targetInk() const;
    void build();
    void layoutControls();
    void placeChannels();
    juce::PopupMenu sourceMenu (int current);
    void chooseRange (bool low);
    void startRange();
    void setPlain (juce::RangedAudioParameter&, float plain);
};

//==============================================================================
/** The strip at the bottom: text only. Phase, slope, oversampling, analyser on the left; in, mix, out, Delta,
    bypass on the right. Texts start at a fixed place, so a longer value moves nothing else. */
class FooterBar : public juce::Component
{
public:
    explicit FooterBar (StMbProcessor&);

    /** The analyser's menu (BandDisplay::AnalyzerMode: off, pre, post, pre + post). */
    std::function<void (int)> onAnalyzerMode;
    void setAnalyzerMode (int);
    int getAnalyzerMode() const noexcept { return analyzerMode; }
    static juce::StringArray getAnalyzerNames() { return { "Off", "Pre", "Post", "Pre + Post" }; }

    /** The menus, as they open now (tests). */
    juce::PopupMenu phaseMenu (int current) const;
    juce::PopupMenu analyzerMenu();
    juce::Array<juce::Component*> getControls();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Menu : public st::Dropdown
    {
        Menu (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& c) : st::Dropdown (p, um), caption (c) {}
        const juce::String caption;
        void paint (juce::Graphics&) override;
    };
    struct Number : public st::NumberBox
    {
        Number (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& c) : st::NumberBox (p, um, c), caption (c) { setFlatStyle (true); }
        const juce::String caption;
        void paint (juce::Graphics&) override;
        void childBoundsChanged (juce::Component*) override;
    };
    struct AnalyzerButton : public juce::Button
    {
        AnalyzerButton() : juce::Button ("Analyzer") {}
        juce::String value;
        void paintButton (juce::Graphics&, bool over, bool down) override;
    };
    /** Plain text; a small light comes on in front of it. */
    struct LightSwitch : public st::ToggleChip
    {
        LightSwitch (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& text);
        void paint (juce::Graphics&) override;
        const juce::String name;
    };

    StMbProcessor& proc;
    Menu phase, slope, quality;
    AnalyzerButton analyzer;
    Number input, mix, output;
    LightSwitch delta, bypass;
    int analyzerMode = 3;
};

} // namespace stmb
