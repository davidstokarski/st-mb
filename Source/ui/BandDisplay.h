#pragma once
#include "BandActions.h"
#include "BandRaster.h"

namespace stmb
{

/** The window behind everything: analyser in the bands' colours, the gain line with a pill per band, live gain change as
    threads at the line, dotted range, edges with grips, joints and the + in the gaps, and the output meter.

    Gestures: click a pill or a band = select. Drag a pill up / down = gain, sideways = move the band (Shift fine, Alt =
    threshold). Drag an edge line or grip = move that edge; close to a neighbour it snaps to it and joins. Joined bands share
    the edge: drag it to move both, click its button to pull them apart. A pill (its gain), an edge and an end of the listening
    range (their frequency) also answer like a knob: double-click = type the value, Cmd (Ctrl on Windows) or Alt click = reset,
    right-click = the parameter's menu with the band's. The whole listening range has nothing to type: double-click resets it.
    Click the + or double-click empty space = add a band; click empty space = select none. Wheel over a band = range, over a
    pill with Cmd = gain, over an edge or an end of the listening range = its frequency. Right-click on a band = its menu.
    Delete removes the selected band, Esc selects none. Click the meter to reset its held value. */
class BandDisplay : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit BandDisplay (StMbProcessor&);
    ~BandDisplay() override { letGo(); }

    /** The selection changed by a gesture in the display: a slot, or -1 for none. */
    std::function<void (int band)> onSelectionChanged;
    void setSelectedBand (int band);
    int getSelectedBand() const noexcept { return selected; }

    enum class AnalyzerMode { off, pre, post, prePost };
    void setAnalyzerMode (AnalyzerMode);
    AnalyzerMode getAnalyzerMode() const noexcept { return analyzerMode; }

    /** Called by the editor on every display frame. */
    void tick (double dt);
    /** What lies behind glass: analyser, shapes and lines without texts, pills and grips (display coordinates). */
    void paintScene (juce::Graphics&);
    /** The part that shows through glass (display coordinates), and a number that goes up when the scene changes there. */
    void setPartBehindGlass (juce::Rectangle<float> part) { raster.setPartBehindGlass (part); }
    juce::uint32 getVersionBehindGlass() const noexcept { return raster.getVersionBehindGlass(); }

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    juce::String getTooltip() override;

    /** The right-click menu of a band (hz = where it was opened). */
    juce::PopupMenu createBandMenu (int band, float hz);

    //== Geometry, in the display's coordinates (gestures, tests, placing things at a band) ==
    static float xForHz (float hz) noexcept;
    static float hzForX (float x) noexcept;
    /** Gain in dB to y and back: even around 0 dB, tighter further out, so that the largest settings still fit. */
    static float yForDb (float db) noexcept;
    static float dbForY (float y) noexcept;
    juce::Rectangle<float> getPillBounds (int band) const;
    /** The grip of a band's edge (shown while the band is selected and that edge is not joined). */
    juce::Rectangle<float> getGripBounds (int band, bool high) const;
    /** The button where two bands touch; empty when the band's high edge is not joined. */
    juce::Rectangle<float> getJointBounds (int lowerBand) const;
    /** The + as it stands now; empty when there is none. */
    juce::Rectangle<float> getPlusBounds() const;
    /** The bar of a custom listening range (selected band only). */
    juce::Rectangle<float> getListenBounds() const;
    juce::Rectangle<float> getMeterBounds() const;
    float getLineY (float x) const;

    /** For pictures and tests: shows these levels (dB at x = 0, 1, 2 ... px) and gain changes instead of the live ones. */
    struct Still { BandRaster::Row preDb {}, postDb {}; std::array<float, kMaxBands> gainChangeDb {}; std::array<float, 2> outDb {}; float outHoldDb = 0.0f;
                   float edgePx = 0.0f; };       // > 0: edges this soft instead of the filters' own shape
    void showStill (std::unique_ptr<Still>);
    /** Moves everything to where it is heading, without easing. */
    void settle();

private:
    StMbProcessor& proc;
    BandActions actions;
    BandRaster raster;
    std::unique_ptr<st::SpectrumAnalyzer> preSpectrum, postSpectrum;
    std::unique_ptr<Still> still;
    int selected = -1;
    AnalyzerMode analyzerMode = AnalyzerMode::prePost;

    // --- what the window shows of a band: everything eases towards the parameters
    /** A handle as a ready picture: their soft shadows are slow to paint, and they look the same in most frames. */
    struct Sprite
    {
        using Key = std::array<juce::uint32, 6>;
        juce::Image image;
        Key key {};
        float scale = 0.0f;
    };

    struct Shown
    {
        BandSettings s;                                     // as of this frame (a removed band keeps its last ones)
        st::Animated presence, low, high, openLow, openHigh, gain, range, change;   // low, high: x; gain, range, change: dB
        st::Animated select, hover, off, readout, readoutY;
        BandRaster::Row weight {};                          // how much of its gain applies at each px
        std::array<float, 6> weightKey { -1.0f };
        bool visible() const noexcept { return presence.current > 0.002f; }
        float centre() const noexcept { return 0.5f * (low.current + high.current); }
        juce::String text;                                  // the readout, as outlines with a dark edge
        juce::Path glyphs;
        struct { juce::Image image; float scale = 0.0f; juce::uint32 ink = 0; bool stale = true; } label;   // the number with its dark edge
        st::Animated lowLit, highLit, jointLit;             // under the pointer
        st::Animated gripLowShown, gripHighShown;           // an edge shared with a neighbour has none
        Sprite pill, gripLow, gripHigh, button;
        float textWidth = 0.0f, untilText = 0.0f;
        int tenths = 100000;
    };
    std::array<Shown, kMaxBands> bands;                      // a removed band eases out
    std::vector<int> order;                                 // shown bands from left to right
    std::array<juce::Range<float>, kMaxBands> territory {}; // the stretch of the window that belongs to a band
    std::array<st::Animated, kMaxBands> joint;              // per lower band
    std::array<int, kMaxBands> above {}, below {};          // joined neighbours, or -1
    bool ready = false;

    st::Animated spectrumAmount, preAmount, preOnly, hint, listen, listenLow, listenHigh, bubble;
    juce::String bubbleText;
    juce::GlyphArrangement labels;                          // the frequencies
    juce::Point<float> bubbleAt;
    int bubblePill = -1;                                    // the band whose pill it stays with, or -1
    bool bubbleOnLine = false;                              // stays above the gain line

    // the + : one at a time, in the widest gap or where the pointer is
    struct { int left = -2, right = -2; juce::Range<float> x; } plusGap;
    st::Animated plus, plusX, plusHover;

    // output meter
    std::array<float, 2> level { -120.0f, -120.0f };
    float outHold = -120.0f;
    double outHoldFor = 0.0;
    std::array<int, 3> meterShown { -1, -1, -1 };
    st::StillPicture<int> meterStill;                       // everything but the bars, by the held value
    uint32_t lastHistory = 0;
    double silentFor = 0.0;

    // --- gestures
    enum class Target { none, empty, body, pill, edgeLow, edgeHigh, joint, plus, listenLow, listenHigh, listenBar, meter };
    struct Hit { Target target = Target::none; int band = -1; bool operator== (const Hit&) const = default; };
    Hit hover, pressed;
    enum class Drag { none, pending, pill, threshold, edge, listen } drag = Drag::none;
    bool gainMoves = false, placeMoves = false;              // which ways a pill drag has taken up
    bool clickSpent = false;                                 // the first click already did something: no double-click from here
    juce::Point<float> pointer { -1000.0f, -1000.0f }, pressedAt;
    juce::Point<float> travelled, raw, origin;               // of the drag: with Shift's slowness, without, and where each way began
    st::PointerTrail trail;                                  // what lies under the pointer stays there
    st::ValueDrag thresholdDrag;                             // the threshold doesn't: it turns like a knob
    float startLow = 0.0f, startHigh = 0.0f, startValue = 0.0f;   // x, x, dB
    float limitLow = 0.0f, limitHigh = 0.0f;                 // Hz: how far a band may be dragged
    BandActions::Edge edge;                                  // that is dragged
    std::vector<juce::RangedAudioParameter*> touched;        // parameters with an open host gesture
    st::WheelTurn wheel;
    Hit wheelOn;                                             // what its turn began on, and the edge, if it is one
    BandActions::Edge wheelEdge;
    st::ValueEntry valueEntry;

    Hit hitAt (juce::Point<float>) const;
    void setHover (Hit);
    void selectFromHere (int band);
    void touch (const juce::String& stepName, int band, std::initializer_list<const char*> suffixes);
    void set (int band, const char* suffix, float plainValue);
    void letGo();
    static bool isEdge (const Hit& h) noexcept { return h.target == Target::edgeLow || h.target == Target::edgeHigh || h.target == Target::joint; }
    BandActions::Edge edgeAt (const Hit& h) const { return actions.getEdge (h.band, h.target != Target::edgeLow); }
    juce::RangedAudioParameter* valueOf (const Hit&) const;  // the one value a handle stands for, or nullptr
    void setValueOf (const Hit&, float plainValue);
    void resetValueOf (const Hit&);
    void typeValueOf (const Hit&);
    void turnWheelOn (const Hit&, const juce::MouseEvent&, const juce::MouseWheelDetails&);
    void addBandItems (juce::PopupMenu&, int band, float hz);
    void dragPill (const juce::MouseEvent&);
    void dragEdge (const juce::MouseEvent&);
    void dragListen (const juce::MouseEvent&);
    void showBubble (const juce::String&, juce::Point<float>);
    void showBubbleAtPill (const juce::String&, int band);
    void showBubbleOnLine (const juce::String&, float x);
    juce::Point<float> besidePill (int band) const;
    float aboveLine (float x) const { return juce::jmax (36.0f, getLineY (x) - 25.0f); }
    bool placeBubble();
    int addAt (float hz);

    // --- frame
    Slope slope = Slope::db24, slopeBefore = Slope::db24;
    st::Animated slopeChange;
    BandRaster::Row gainDb {}, rangeY {};
    bool readBands (double dt);                              // true: something about the shapes' places or colours moved
    bool updateSpectrum (double dt);
    bool updateChange (double dt);
    bool updatePlus (double dt);
    juce::Range<float> updateReadouts (double dt);           // the rows where something moved
    bool updateListen (double dt);
    void updateMeter (double dt);
    void updateOrder();
    void updateWeights (Shown&);
    void buildColours();
    void buildLevels();
    void buildGain();
    void buildChange();
    void buildDots();
    void buildEdges();
    bool hasFreeSlot() const;
    juce::Colour inkOf (int b) const;
    float widthOf (int b) const noexcept { return bands[(size_t) b].high.current - bands[(size_t) b].low.current; }
    float pillWidth (int b) const;

    // --- paint
    void paintFrequencies (juce::Graphics&);
    void paintReadout (juce::Graphics&, int b);
    void renderLabel (Shown&, float scale, juce::Colour ink);
    void drawOnPixels (juce::Graphics&, const juce::Image&, juce::Point<float> at, float alpha) const;
    void paintSprite (juce::Graphics&, Sprite&, const Sprite::Key&, juce::Rectangle<float> r, float alpha, const std::function<void (juce::Graphics&, juce::Rectangle<float>)>& paintIt);
    void paintPill (juce::Graphics&, int b);
    void paintGrip (juce::Graphics&, Sprite&, juce::Rectangle<float>, juce::Colour, float alpha);
    void paintJoint (juce::Graphics&, int lower);
    void paintPlus (juce::Graphics&);
    void paintListen (juce::Graphics&);
    void paintMeter (juce::Graphics&);
    void paintBubble (juce::Graphics&);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BandDisplay)
};

} // namespace stmb
