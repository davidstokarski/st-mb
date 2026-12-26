#pragma once
#include "ui/BandRaster.h"

namespace stmb::plain
{

/** The display's picture drawn the plain way: every row of every frame anew, pixel by pixel. What `stmb::BandRaster` leaves
    out must not be seen, so the tests compare the two. */
class BandRaster
{
public:
    static constexpr int kGrid = 988;              // the curves are given at x = 0, 1, 2 ... px
    using Row = stmb::BandRaster::Row;
    using Ink = stmb::BandRaster::Ink;
    using Scene = stmb::BandRaster::Scene;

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

} // namespace stmb::plain
namespace stmb::plain
{

namespace
{
    inline float clamp01 (float v) noexcept { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

    /** Where a component's top left falls between two device pixels, at `scale` device pixels to a px of its own. */
    juce::Point<float> pixelPhase (const juce::Component& c, float scale)
    {
        auto* window = c.getTopLevelComponent();
        const float own = juce::Component::getApproximateScaleFactorForComponent (&c);
        if (window == nullptr || own <= 0.0f) return {};
        const auto p = window->getLocalPoint (&c, juce::Point<float>()) * (scale / own);
        auto part = [] (float v) { const float f = std::round ((v - std::floor (v)) * 16.0f) / 16.0f; return f >= 1.0f ? 0.0f : f; };
        return { part (p.x), part (p.y) };
    }

    /** An opaque colour laid over a premultiplied pixel with opacity `a` (0..256); two channels at a time. */
    inline void blend (juce::uint32& p, juce::uint32 colour, juce::uint32 a) noexcept
    {
        constexpr juce::uint32 odd = 0x00ff00ffu, half = 0x00800080u;
        const juce::uint32 keep = 256u - a;
        p = ((((colour & odd) * a + (p & odd) * keep + half) >> 8) & odd)
          | (((((colour >> 8) & odd) * a + ((p >> 8) & odd) * keep + half)) & ~odd);
    }

    inline juce::uint32 pack (float r, float g, float b) noexcept
    {
        return 0xff000000u | ((juce::uint32) (r * 255.0f + 0.5f) << 16) | ((juce::uint32) (g * 255.0f + 0.5f) << 8) | (juce::uint32) (b * 255.0f + 0.5f);
    }

    constexpr float fine = 0.8f;                                             // a fine line (px)
    constexpr float levelThreads[] = { 0.3f, 0.22f, 0.16f, 0.11f, 0.07f };   // the analyser's nested lines, below its main one
    constexpr int shapeThreads = 7;                                          // steps between the gain line and the live change
}

void BandRaster::prepare (juce::Graphics& g, const juce::Component& owner)
{
    const float wanted = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto where = pixelPhase (owner, wanted);
    if (image.isNull() || std::abs (wanted - scale) > 0.001f || where != phase)
    {
        scale = wanted;
        phase = where;
        const auto device = (juce::Rectangle<float> (0.0f, top, right, bottom - top) * scale + phase).getSmallestIntegerContainer();
        origin = device.getPosition();
        const int w = juce::jmax (1, device.getWidth()), h = juce::jmax (1, device.getHeight());
        if (image.isNull() || image.getWidth() != w || image.getHeight() != h) image = juce::Image (juce::Image::ARGB, w, h, false);
        for (auto* v : { &post, &pre, &gain, &change, &upper, &lower, &softPost, &softPre, &softUpper, &softLower, &edge, &line, &alpha, &select, &open,
                         &fill.r, &fill.g, &fill.b, &fill.a, &zone.r, &zone.g, &zone.b, &zone.a, &lineAlpha, &gainAlpha,
                         &reachUp, &reachDown, &across })
            v->assign ((size_t) w, 0.0f);
        for (auto* v : { &lineInk, &gainInk, &zoneInk, &flatInk }) v->assign ((size_t) w, 0u);

        taps.resize ((size_t) w);
        for (int x = 0; x < w; ++x)
        {
            const float px = ((float) (origin.x + x) + 0.5f - phase.x) / scale;
            const float at = juce::jlimit (0.0f, (float) kGrid - 1.001f, px);
            const int i = (int) at;
            const float t = at - (float) i, t2 = t * t, t3 = t2 * t;
            taps[(size_t) x] = { i, { -0.5f * t3 + t2 - 0.5f * t, 1.5f * t3 - 2.5f * t2 + 1.0f, -1.5f * t3 + 2.0f * t2 + 0.5f * t, 0.5f * t3 - 0.5f * t2 } };
            // the picture melts into the window at both ends
            edge[(size_t) x] = juce::jmin (clamp01 (px / 30.0f), clamp01 ((plotRight - px) / 32.0f));
        }
        rowFade.resize ((size_t) h);
        edgeFade.resize ((size_t) h);
        for (int y = 0; y < h; ++y)
        {
            const float py = ((float) (origin.y + y) + 0.5f - phase.y) / scale;
            rowFade[(size_t) y] = clamp01 ((levelFadeTo - py) / (levelFadeTo - levelFadeFrom));
            const float along = (py - edgeTop) / (edgeBottom - edgeTop);
            edgeFade[(size_t) y] = juce::jmax (0.0f, along < 0.12f ? 0.34f * along / 0.12f : along < 0.8f ? juce::jmap (along, 0.12f, 0.8f, 0.34f, 0.2f) : 0.2f * (1.0f - along) / 0.2f);
        }
        dirty = true;
    }
    if (dirty) render();
    dirty = false;
}

void BandRaster::draw (juce::Graphics& g, const juce::Component& owner)
{
    prepare (g, owner);
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::translation ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
    g.setOpacity (1.0f);
    g.drawImageAt (image, 0, 0);
}

void BandRaster::drawSoft (juce::Graphics& g, const juce::Component& owner)
{
    prepare (g, owner);

    // blocks of about 4 px, only those in the clip
    const int f = juce::jmax (2, juce::roundToInt (4.0f * scale));
    const auto clip = (g.getClipBounds().toFloat() * scale + phase).getSmallestIntegerContainer().translated (-origin.x, -origin.y);
    const int bx0 = juce::jmax (0, clip.getX() / f - 1), by0 = juce::jmax (0, clip.getY() / f - 1);
    const int bx1 = juce::jmin (image.getWidth() / f, clip.getRight() / f + 2), by1 = juce::jmin (image.getHeight() / f, clip.getBottom() / f + 2);
    if (bx1 <= bx0 || by1 <= by0) return;

    juce::Image reduced (juce::Image::ARGB, bx1 - bx0, by1 - by0, false, juce::SoftwareImageType());
    {
        const juce::Image::BitmapData src (image, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dst (reduced, juce::Image::BitmapData::writeOnly);
        std::vector<juce::uint32> sums ((size_t) (bx1 - bx0) * 4);
        const auto area = (juce::uint32) (f * f);
        for (int by = by0; by < by1; ++by)
        {
            std::fill (sums.begin(), sums.end(), 0u);
            for (int y = by * f; y < (by + 1) * f; ++y)
            {
                const auto* p = src.getPixelPointer (bx0 * f, y);
                for (auto* s = sums.data(); s != sums.data() + sums.size(); s += 4)
                    for (int i = 0; i < f; ++i, p += 4)
                        for (int c = 0; c < 4; ++c) s[c] += p[c];
            }
            auto* d = dst.getLinePointer (by - by0);
            for (size_t i = 0; i < sums.size(); ++i) d[i] = (juce::uint8) (sums[i] / area);
        }
    }
    g.setOpacity (1.0f);
    g.drawImageTransformed (reduced, juce::AffineTransform::translation ((float) bx0, (float) by0).scaled ((float) f)
                                         .translated ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
}

//==============================================================================
void BandRaster::sampleY (const Row& in, std::vector<float>& out) const
{
    for (size_t x = 0; x < taps.size(); ++x)
    {
        const auto& t = taps[x];
        const float* p = in.data() + t.i;
        const float before = t.i > 0 ? p[-1] : p[0], after = t.i + 2 < kGrid ? p[2] : p[1];
        out[x] = toImageY (t.w[0] * before + t.w[1] * p[0] + t.w[2] * p[1] + t.w[3] * after);
    }
}

void BandRaster::sampleFlat (const Row& in, std::vector<float>& out) const
{
    for (size_t x = 0; x < taps.size(); ++x) out[x] = in[(size_t) taps[x].i];
}

void BandRaster::sampleInk (const Ink& in, std::vector<juce::uint32>& ink, std::vector<float>& a) const
{
    for (size_t x = 0; x < taps.size(); ++x)
    {
        const auto i = (size_t) taps[x].i;
        ink[x] = pack (in.r[i], in.g[i], in.b[i]);
        a[x] = in.a[i];
    }
}

/** Draws a line given as one y per pixel column. `a` = its opacity per column, times `strength`. */
void BandRaster::stroke (juce::Image::BitmapData& bd, const std::vector<float>& y, float width, const std::vector<juce::uint32>& ink,
                         const std::vector<float>& a, float strength, bool fades)
{
    const int w = bd.width, h = bd.height, rowStep = bd.lineStride / 4;
    const float half = 0.5f * width * scale, full = juce::jmin (1.0f, 2.0f * half), outside = half + 0.5f;
    const int beside = (int) std::ceil (half);

    // The distance from the line is measured across its slope (`across` = px across per row); but it reaches no further up or
    // down than the line itself does within its own width to both sides, so peaks stay peaks. Loops the compiler can widen.
    const float* mid = y.data();
    float *up = reachUp.data(), *down = reachDown.data(), *per = across.data();
    std::copy (y.begin(), y.end(), reachUp.begin());
    std::copy (y.begin(), y.end(), reachDown.begin());
    for (int k = 1; k <= beside; ++k)
    {
        for (int x = k; x < w; ++x)     { up[x] = juce::jmin (up[x], mid[x - k]); down[x] = juce::jmax (down[x], mid[x - k]); }
        for (int x = 0; x < w - k; ++x) { up[x] = juce::jmin (up[x], mid[x + k]); down[x] = juce::jmax (down[x], mid[x + k]); }
    }
    for (int x = 1; x < w - 1; ++x)
    {
        const float slope = 0.5f * (mid[x + 1] - mid[x - 1]);
        per[x] = 1.0f / std::sqrt (1.0f + slope * slope);
    }
    per[0] = per[juce::jmin (1, w - 1)];
    per[w - 1] = per[juce::jmax (0, w - 2)];

    for (int x = 0; x < w; ++x)
    {
        const float opacity = strength * a[(size_t) x], yc = mid[x];
        if (opacity * (fades ? rowFade[(size_t) juce::jlimit (0, h - 1, (int) yc)] : 1.0f) < 0.004f) continue;
        const float lo = up[x] - outside, hi = down[x] + outside, perRow = per[x], reach = outside / perRow;
        const int r0 = juce::jmax (0, (int) juce::jmax (lo, yc - reach)), r1 = juce::jmin (h - 1, (int) juce::jmin (hi, yc + reach));
        if (r0 > r1) continue;

        const float most = 256.0f * opacity;
        const auto colour = ink[(size_t) x];
        auto* px = reinterpret_cast<juce::uint32*> (bd.getPixelPointer (x, r0));
        for (int row = r0; row <= r1; ++row, px += rowStep)
        {
            const float yy = (float) row + 0.5f;
            float cover = juce::jmin (juce::jmin (full, outside - std::abs (yy - yc) * perRow), juce::jmin (yy - lo, hi - yy));
            if (fades) cover *= rowFade[(size_t) row];
            if (cover > 0.0f) blend (*px, colour, (juce::uint32) (most * cover + 0.5f));
        }
    }
}

/** A short dash with round ends. */
void BandRaster::splat (juce::Image::BitmapData& bd, const Scene::Dot& d) const
{
    const float x = toImageX (d.x), y = toImageY (d.y), halfLength = 0.4f * scale, radius = 0.48f * scale, reach = halfLength + radius + 0.5f;
    const int x0 = juce::jmax (0, (int) std::floor (x - reach)), x1 = juce::jmin (bd.width - 1, (int) std::ceil (x + reach));
    const int y0 = juce::jmax (0, (int) std::floor (y - reach)), y1 = juce::jmin (bd.height - 1, (int) std::ceil (y + reach));
    if (x0 > x1) return;
    const float most = 256.0f * d.alpha * edge[(size_t) juce::jlimit (0, bd.width - 1, (int) x)];
    for (int yy = y0; yy <= y1; ++yy)
        for (int xx = x0; xx <= x1; ++xx)
        {
            const float px = (float) xx + 0.5f - x, py = (float) yy + 0.5f - y;
            const float along = juce::jlimit (-halfLength, halfLength, px * d.dx + py * d.dy);
            const float cover = clamp01 (radius + 0.5f - std::hypot (px - along * d.dx, py - along * d.dy));
            if (cover > 0.0f) blend (*reinterpret_cast<juce::uint32*> (bd.getPixelPointer (xx, yy)), d.argb, (juce::uint32) (most * cover + 0.5f));
        }
}

/** A fine vertical line that fades out at both ends. */
void BandRaster::upright (juce::Image::BitmapData& bd, const Scene::Edge& e) const
{
    const float x0 = toImageX (e.x - 0.48f), x1 = toImageX (e.x + 0.48f);
    const auto ink = st::Theme::get().curve.getARGB() | 0xff000000u;
    for (int x = juce::jmax (0, (int) std::floor (x0)); x < juce::jmin (bd.width, (int) std::ceil (x1)); ++x)
    {
        const float most = 256.0f * e.alpha * (juce::jmin (x1, (float) x + 1.0f) - juce::jmax (x0, (float) x));
        for (int y = 0; y < bd.height; ++y)
            if (const auto a = (juce::uint32) (juce::jmin (256.0f, most * edgeFade[(size_t) y]) + 0.5f); a > 0)
                blend (*reinterpret_cast<juce::uint32*> (bd.getPixelPointer (x, y)), ink, a);
    }
}

/** The fills of one pixel row: the level before processing in grey, over it the output in the bands' colours, over that the
    shapes between the gain line and the live gain change. */
template <bool withSpectrum, bool withShapes>
void BandRaster::fillRow (juce::uint32* px, float yy, float fade, float preAlpha) const
{
    const size_t w = edge.size();
    const auto grey = st::Theme::get().textFaint;
    const float gr = grey.getFloatRed(), gg = grey.getFloatGreen(), gb = grey.getFloatBlue();
    const float *e = edge.data(), *tp = post.data(), *sp = softPost.data(), *tr = pre.data(), *sr = softPre.data();
    const float *fr = fill.r.data(), *fg = fill.g.data(), *fb = fill.b.data(), *fa = fill.a.data();
    const float *up = upper.data(), *lo = lower.data(), *su = softUpper.data(), *sl = softLower.data();
    const float *zr = zone.r.data(), *zg = zone.g.data(), *zb = zone.b.data(), *za = zone.a.data();
    for (size_t x = 0; x < w; ++x)
    {
        float a = 0.0f, r = 0.0f, g = 0.0f, b = 0.0f;
        if constexpr (withSpectrum)
        {
            const float under = clamp01 ((yy - tr[x]) * sr[x] + 0.5f) * preAlpha, over = clamp01 ((yy - tp[x]) * sp[x] + 0.5f) * fa[x] * fade;
            const float rest = under * (1.0f - over);
            a = over + rest;
            r = fr[x] * over + gr * rest;
            g = fg[x] * over + gg * rest;
            b = fb[x] * over + gb * rest;
        }
        if constexpr (withShapes)
        {
            const float s = (clamp01 ((yy - up[x]) * su[x] + 0.5f) - clamp01 ((yy - lo[x]) * sl[x] + 0.5f)) * za[x], keep = 1.0f - s;
            a = a * keep + s;
            r = r * keep + zr[x] * s;
            g = g * keep + zg[x] * s;
            b = b * keep + zb[x] * s;
        }
        const float m = 255.0f * e[x];
        // premultiplied 0xAARRGGBB, JUCE's pixel layout on macOS and Windows
        px[x] = ((juce::uint32) (int) (a * m + 0.5f) << 24) | ((juce::uint32) (int) (r * m + 0.5f) << 16)
              | ((juce::uint32) (int) (g * m + 0.5f) << 8) | (juce::uint32) (int) (b * m + 0.5f);
    }
}

void BandRaster::render()
{
    const auto& t = st::Theme::get();
    const int w = image.getWidth(), h = image.getHeight();
    const auto columns = (size_t) w;
    const bool spectrum = scene.spectrum > 0.004f, before = spectrum && scene.preLine > 0.004f;

    // a steep edge crosses several rows within one column: spread it over as many
    auto softness = [w] (const std::vector<float>& y, std::vector<float>& s)
    {
        for (int x = 0; x < w; ++x)
            s[(size_t) x] = 1.0f / juce::jmax (1.0f, 0.5f * std::abs (y[(size_t) juce::jmin (w - 1, x + 1)] - y[(size_t) juce::jmax (0, x - 1)]));
    };
    if (spectrum)
    {
        sampleY (scene.post, post);
        sampleY (scene.pre, pre);
        softness (post, softPost);
        softness (pre, softPre);
        sampleFlat (scene.fill.r, fill.r);
        sampleFlat (scene.fill.g, fill.g);
        sampleFlat (scene.fill.b, fill.b);
        sampleFlat (scene.fill.a, fill.a);
        sampleInk (scene.line, lineInk, lineAlpha);
    }
    sampleY (scene.gain, gain);
    sampleY (scene.change, change);
    sampleInk (scene.gainLine, gainInk, gainAlpha);
    sampleFlat (scene.zone.r, zone.r);
    sampleFlat (scene.zone.g, zone.g);
    sampleFlat (scene.zone.b, zone.b);
    sampleFlat (scene.zone.a, zone.a);
    sampleFlat (scene.select, select);

    float shapeTop = (float) h, shapeBottom = 0.0f;
    for (size_t x = 0; x < columns; ++x)
    {
        upper[x] = juce::jmin (gain[x], change[x]);
        lower[x] = juce::jmax (gain[x], change[x]);
        // the shape's lines begin where it has opened a little; no gain change = no second line along the gain line
        open[x] = clamp01 ((lower[x] - upper[x]) / (3.0f * scale)) * zone.a[x];
        if (open[x] > 0.0f) { shapeTop = juce::jmin (shapeTop, upper[x]); shapeBottom = juce::jmax (shapeBottom, lower[x]); }
        zoneInk[x] = pack (zone.r[x], zone.g[x], zone.b[x]);
        zone.a[x] = open[x] * (0.12f + 0.08f * select[x]);
    }
    softness (upper, softUpper);
    softness (lower, softLower);

    juce::Image::BitmapData bd (image, juce::Image::BitmapData::writeOnly);
    const int firstShape = juce::jlimit (0, h, (int) std::floor (shapeTop) - 1), lastShape = juce::jlimit (0, h, (int) std::ceil (shapeBottom) + 1);
    const int firstLevel = ! spectrum ? h : juce::jlimit (0, h, (int) std::floor (juce::jmin (*std::min_element (post.begin(), post.end()),
                                                                                              *std::min_element (pre.begin(), pre.end()))) - 2);
    const float greyTop = toImageY (165.0f), greyBottom = toImageY (469.0f);
    for (int y = 0; y < h; ++y)
    {
        auto* px = reinterpret_cast<juce::uint32*> (bd.getLinePointer (y));
        const float yy = (float) y + 0.5f, fade = rowFade[(size_t) y] * scene.spectrum;
        const float preAlpha = 0.42f * fade * scene.preLine * juce::jmap (clamp01 ((yy - greyTop) / (greyBottom - greyTop)), 0.34f, 0.05f);
        const bool level = y >= firstLevel && fade > 0.0f, shape = y >= firstShape && y < lastShape;
        if (level && shape) fillRow<true, true> (px, yy, fade, preAlpha);
        else if (level)     fillRow<true, false> (px, yy, fade, preAlpha);
        else if (shape)     fillRow<false, true> (px, yy, fade, preAlpha);
        else                juce::zeromem (px, columns * 4);
    }

    if (spectrum)
    {
        if (before)
        {
            std::fill (flatInk.begin(), flatInk.end(), t.spectrum.getARGB() | 0xff000000u);
            stroke (bd, pre, fine, flatInk, edge, 0.3f * scene.preLine * scene.spectrum, true);
        }
        for (size_t x = 0; x < columns; ++x) alpha[x] = lineAlpha[x] * edge[x] * scene.spectrum;
        stroke (bd, post, 1.28f, lineInk, alpha, 0.9f, true);
        const float floorY = toImageY (levelFadeTo);
        for (int k = 0; k < (int) std::size (levelThreads); ++k)
        {
            const float lean = 0.1f * (float) (k + 1);
            for (size_t x = 0; x < columns; ++x) line[x] = post[x] + (floorY - post[x]) * lean;
            stroke (bd, line, fine, lineInk, alpha, levelThreads[k], true);
        }
    }

    if (shapeBottom > shapeTop)
    {
        for (int k = 1; k < shapeThreads; ++k)
        {
            const float part = (float) k / (float) shapeThreads, strength = 1.0f - (float) k / (float) (shapeThreads + 2);
            for (size_t x = 0; x < columns; ++x)
            {
                line[x] = change[x] + (gain[x] - change[x]) * part;
                alpha[x] = open[x] * edge[x] * (0.34f + 0.21f * select[x]);
            }
            stroke (bd, line, fine, zoneInk, alpha, strength, false);
        }
        // two passes instead of a width that varies along the line
        for (size_t x = 0; x < columns; ++x) alpha[x] = open[x] * edge[x] * 0.8f * (1.0f - select[x]);
        stroke (bd, change, 1.2f, zoneInk, alpha, 1.0f, false);
        for (size_t x = 0; x < columns; ++x) alpha[x] = open[x] * edge[x] * select[x];
        stroke (bd, change, 1.6f, zoneInk, alpha, 1.0f, false);
    }
    for (const auto& d : scene.dots) splat (bd, d);

    // the gain line on a dark edge, so it stays clear of what lies behind it
    std::fill (flatInk.begin(), flatInk.end(), 0xff000000u);
    for (size_t x = 0; x < columns; ++x) alpha[x] = edge[x] * gainAlpha[x];
    stroke (bd, gain, 4.8f, flatInk, edge, 0.5f, false);
    stroke (bd, gain, 1.76f, gainInk, alpha, 1.0f, false);
    for (const auto& e : scene.edges) upright (bd, e);
}

} // namespace stmb::plain
