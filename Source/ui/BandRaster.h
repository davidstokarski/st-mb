#pragma once
#include "../Params.h"

namespace stmb
{

/** The moving part of the display as one picture: the analyser with its woven threads, the gain line, and the live gain
    change of the bands as shaded shapes with threads.

    Everything in it is a function of x, so it writes the pixels itself, column by column, into one image at the display's
    resolution: some sixteen soft lines, the fills and all fades cost a fraction of what filling and stroking paths would. */
class BandRaster
{
public:
    static constexpr int kGrid = 988;              // the curves are given at x = 0, 1, 2 ... px
    using Row = std::array<float, kGrid>;
    struct Ink { Row r {}, g {}, b {}, a {}; };     // a colour along x

    /** One frame. The display fills it in (y and x in the display's coordinates). */
    struct Scene
    {
        // analyser
        Row post {}, pre {};                        // y of the filled curve and of the faint line before processing
        Ink fill, line;                             // of the filled curve (alpha of the main line; its threads follow it)
        float spectrum = 1.0f, preLine = 1.0f;      // 0..1: shown at all
        // bands
        Row gain {}, change {};                     // y of the gain line, and of the gain with the live gain change
        Ink gainLine;
        Ink zone;                                   // colour of the band that owns a place; alpha = its presence
        Row select {};                              // 0..1: how much the place belongs to the selected band
        struct Dot { float x, y, dx, dy, alpha; juce::uint32 argb; };   // dx, dy: direction (unit length)
        std::vector<Dot> dots;                      // the dotted line of the range
        struct Edge { float x, alpha; };
        std::vector<Edge> edges;                    // the bands' vertical lines, over everything else
    };

    static constexpr float top = 4.0f, bottom = 502.0f, right = 986.0f;       // what the picture covers
    static constexpr float plotRight = 982.4f;                                 // 20 kHz
    static constexpr float edgeTop = 5.0f, edgeBottom = 469.0f;                // the vertical lines
    static constexpr float levelFadeFrom = 350.8f, levelFadeTo = 500.8f;       // the analyser thins out between these two y

    Scene scene;
    void markDirty() noexcept { dirty = true; }

    /** `owner` = the component being painted (its place on the pixel grid keeps the fine lines sharp). */
    void draw (juce::Graphics&, const juce::Component& owner);
    /** The same picture averaged down to a few px, only where the graphics' clip is: for what is blurred anyway. */
    void drawSoft (juce::Graphics&, const juce::Component& owner);
    /** Device px per px, and where the component starts between two device px, as of the last draw. */
    float getScale() const noexcept { return scale; }
    juce::Point<float> getPhase() const noexcept { return phase; }

private:
    juce::Image image;
    bool dirty = true;
    float scale = 0.0f;                 // image px per px
    juce::Point<float> phase;           // where the component starts between two device px
    juce::Point<int> origin;            // device px from the component's corner to the image's

    // per pixel column
    struct Tap { int i; float w[4]; };
    std::vector<Tap> taps;
    std::vector<float> post, pre, gain, change, upper, lower, softPost, softPre, softUpper, softLower, edge, line, alpha, select, open;
    struct Inks { std::vector<float> r, g, b, a; };
    Inks fill, zone;
    std::vector<juce::uint32> lineInk, gainInk, zoneInk, flatInk;
    std::vector<float> lineAlpha, gainAlpha, rowFade, edgeFade;
    std::vector<float> reachUp, reachDown, across;             // of the line being stroked

    void prepare (juce::Graphics&, const juce::Component&);
    void render();
    void sampleY (const Row&, std::vector<float>& out) const;
    void sampleFlat (const Row&, std::vector<float>& out) const;
    void sampleInk (const Ink&, std::vector<juce::uint32>& ink, std::vector<float>& a) const;
    template <bool withSpectrum, bool withShapes> void fillRow (juce::uint32*, float y, float fade, float preAlpha) const;
    void stroke (juce::Image::BitmapData&, const std::vector<float>& y, float width, const std::vector<juce::uint32>& ink,
                 const std::vector<float>& a, float strength, bool fades);
    void splat (juce::Image::BitmapData&, const Scene::Dot&) const;
    void upright (juce::Image::BitmapData&, const Scene::Edge&) const;
    float toImageY (float y) const noexcept { return y * scale + phase.y - (float) origin.y; }
    float toImageX (float x) const noexcept { return x * scale + phase.x - (float) origin.x; }
};

} // namespace stmb
