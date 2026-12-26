#pragma once
#include "../Params.h"

namespace stmb
{

/** The moving part of the display as one picture: the analyser with its woven threads, the gain line, and the live gain
    change of the bands as shaded shapes with threads.

    Everything in it is a function of x, so it writes the pixels itself, column by column, at the display's resolution:
    some sixteen soft lines, the fills and all fades cost a fraction of what filling and stroking paths would.

    From one frame to the next most of the picture stays as it is: nothing is drawn above the curves, and deep below them
    there is only the plain fill. So `update` finds out for every block of columns which rows look different, and only
    those are drawn again. The picture is kept in strips, because the system takes over a changed image as a whole. */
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
    /** To be called when these parts of the scene have been changed. Returns the y between which the picture looks different
        from the one last drawn (all of it before the first one). */
    enum What { levels = 1, liveChange = 2, bands = 4, everything = 7 };    // post and pre; change; all the rest too
    juce::Range<float> update (int what);

    /** `owner` = the component being painted (its place on the pixel grid keeps the fine lines sharp). */
    void draw (juce::Graphics&, const juce::Component& owner);
    /** The same picture averaged down to a few px, only where the graphics' clip is: for what is blurred anyway. */
    void drawSoft (juce::Graphics&, const juce::Component& owner);
    /** Device px per px, and where the component starts between two device px, as of the last draw. */
    float getScale() const noexcept { return scale; }
    juce::Point<float> getPhase() const noexcept { return phase; }

    /** The part of the picture that shows through glass, and a number that goes up whenever `update` finds a change in it. */
    void setPartBehindGlass (juce::Rectangle<float> part) { behindGlass = part; }
    juce::uint32 getVersionBehindGlass() const noexcept { return glassVersion; }

private:
    float scale = 0.0f;                 // image px per px
    juce::Point<float> phase;           // where the component starts between two device px
    juce::Point<int> origin;            // device px from the component's corner to the picture's
    int width = 0, height = 0;          // of the picture
    std::vector<juce::Image> strips;    // stripRows high (the last one lower), from top to bottom
    int stripRows = 0;

    // Which rows of a block of columns ...
    static constexpr int blockWidth = 16;
    struct Rows
    {
        int from = 1 << 24, to = 0;
        bool isEmpty() const noexcept { return from >= to; }
        bool contains (int row) const noexcept { return row >= from && row < to; }
        bool meets (Rows r) const noexcept { return juce::jmax (from, r.from) < juce::jmin (to, r.to); }
        void include (Rows r) noexcept { if (! r.isEmpty()) { from = juce::jmin (from, r.from); to = juce::jmax (to, r.to); } }
    };
    struct Block
    {
        Rows levels;        // ... hold the analyser's lines or an edge of its fills: above there is nothing, below only the plain fill
        Rows shape;         // ... the live gain change
        Rows line;          // ... the gain line
        Rows front;         // ... dots and edges
        Rows waiting;       // ... look different from what is in the images
        Rows blank;         // ... are known to be empty in the images: between the bands' lines and the curves
        int plainFrom = 0;  // from here down `plain` holds the plain fill
        bool tinted = true; // their colours have changed since the last drawing
    };
    struct Changes { bool levels = false, tint = false, shape = false, line = false; Rows rows; };
    std::vector<Block> blocks;
    std::vector<Changes> changes;               // per block, while looking
    std::unique_ptr<juce::uint32[]> plain;      // the picture without any lines, as if both curves were above it
    std::vector<juce::uint32*> rowStart;        // of the strips, while drawing
    std::vector<Scene::Dot> dots;               // as in the images
    std::vector<Scene::Edge> edges;
    float shownSpectrum = -1.0f, shownPreLine = -1.0f;
    juce::Rectangle<float> behindGlass;
    juce::uint32 glassVersion = 0;

    // per pixel column
    struct Tap { int i; float w[4]; };
    std::vector<Tap> taps;
    std::vector<float> post, pre, gain, change, upper, lower, softPost, softPre, softUpper, softLower, edge, line, alpha, select, open, zoneAlpha;
    struct Inks { std::vector<float> r, g, b, a; };
    Inks fill, zone;
    std::vector<juce::uint32> lineInk, gainInk, zoneInk, flatInk;
    std::vector<float> lineAlpha, gainAlpha;
    std::vector<float> rowFade, edgeFade, levelFade, preAlpha;     // per row

    void prepare (juce::Graphics&, const juce::Component&);
    void look (int what);
    Rows levelRows (int x0, int n) const;
    Rows shapeRows (int x0, int n) const;
    Rows lineRows (int x0, int n) const;
    Rows rowsAround (float first, float last) const noexcept;
    juce::Rectangle<int> placeOf (const Scene::Dot&) const;
    juce::Rectangle<int> placeOf (const Scene::Edge&) const;
    void render();
    void fillColumns (Block&, int x0, int n, int from, int to);
    enum class Fill { plainLevels, levels, shape, both };
    template <Fill what> void fillRows (int x0, int n, int from, int to, bool intoPlain) const;
    template <Fill what, int N> void fillRows (int x0, int from, int to, bool intoPlain) const;
    void stroke (Rows Block::* where, const std::vector<float>& y, float lineWidth, const std::vector<juce::uint32>& ink,
                 const std::vector<float>& a, float strength, bool fades) const;
    struct Line { const juce::uint32* ink; const float* alpha; float strength, outside, full; bool fades; };
    template <int N> void strokeColumns (const Line&, Rows clip, int x, const float* yc, const float* up, const float* down, const float* perRow) const;
    void splat (const Scene::Dot&) const;
    void upright (const Scene::Edge&) const;
    float toImageY (float y) const noexcept { return y * scale + phase.y - (float) origin.y; }
    float toImageX (float x) const noexcept { return x * scale + phase.x - (float) origin.x; }
    float fromImageY (int row) const noexcept { return ((float) (row + origin.y) - phase.y) / scale; }
};

} // namespace stmb
