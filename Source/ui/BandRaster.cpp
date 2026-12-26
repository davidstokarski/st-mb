#include "BandRaster.h"
#include <deque>

namespace stmb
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

    /** An opaque colour laid over a premultiplied pixel with opacity `a` (0..256); two channels at a time.
        (c a + p (256 - a) is p 256 + (c - p) a: what one channel borrows from the other comes back in the sum.) */
    constexpr juce::uint32 oddBytes = 0x00ff00ffu, halves = 0x00800080u;
    inline void blend (juce::uint32& p, juce::uint32 colourOdd, juce::uint32 colourEven, juce::uint32 a) noexcept
    {
        const juce::uint32 odd = p & oddBytes, even = (p >> 8) & oddBytes;
        p = ((((odd << 8) + halves + (colourOdd - odd) * a) >> 8) & oddBytes) | (((p & ~oddBytes) + halves + (colourEven - even) * a) & ~oddBytes);
    }
    inline void blend (juce::uint32& p, juce::uint32 colour, juce::uint32 a) noexcept { blend (p, colour & oddBytes, (colour >> 8) & oddBytes, a); }

    inline juce::uint32 pack (float r, float g, float b) noexcept
    {
        return 0xff000000u | ((juce::uint32) (r * 255.0f + 0.5f) << 16) | ((juce::uint32) (g * 255.0f + 0.5f) << 8) | (juce::uint32) (b * 255.0f + 0.5f);
    }

    /** For lists of plain numbers. */
    template <typename T>
    bool same (const std::vector<T>& a, const std::vector<T>& b) noexcept
    {
        return a.size() == b.size() && (a.empty() || std::memcmp (a.data(), b.data(), a.size() * sizeof (T)) == 0);
    }

    /** A curve around one block of columns: up to `reach` columns beside it can be read too (its ends go on level). */
    struct Around
    {
        static constexpr int reach = 8;
        Around (const std::vector<float>& y, int x0, int n)
        {
            const int w = (int) y.size();
            if (x0 >= reach && x0 + n + reach <= w) { p = y.data() + x0; return; }
            for (int i = -reach; i < n + reach; ++i) copy[i + reach] = y[(size_t) juce::jlimit (0, w - 1, x0 + i)];
            p = copy + reach;
        }
        float operator[] (int i) const noexcept { return p[i]; }
        const float* p;
        float copy[16 + 2 * reach];
    };

    constexpr float fine = 0.8f;                                             // a fine line (px)
    constexpr float levelLine = 1.28f, gainLine = 1.76f, gainShade = 4.8f, changeLine = 1.2f, changeLineSelected = 1.6f;
    constexpr float levelThreads[] = { 0.3f, 0.22f, 0.16f, 0.11f, 0.07f };   // the analyser's nested lines, below its main one
    constexpr float threadStep = 0.1f;                                       // of the way down to where the analyser ends
    constexpr int shapeThreads = 7;                                          // steps between the gain line and the live change
    // Low strips would copy less, but every image that is drawn costs something of its own (narrower ones cost far more).
    constexpr float stripHeight = 128.0f;                                    // px
}

void BandRaster::prepare (juce::Graphics& g, const juce::Component& owner)
{
    const float wanted = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto where = pixelPhase (owner, wanted);
    const auto device = (juce::Rectangle<float> (0.0f, top, right, bottom - top) * wanted + where).getSmallestIntegerContainer();
    const int w = juce::jmax (1, device.getWidth()), h = juce::jmax (1, device.getHeight());
    // strips fit together without a seam only where their pixels are the window's
    const bool fits = st::paint::onPixelGrid (g, owner, (device.toFloat() - where) / wanted);
    const int rows = fits ? juce::roundToInt (stripHeight * wanted) : h;
    if (strips.empty() || std::abs (wanted - scale) > 0.001f || where != phase || rows != stripRows)
    {
        scale = wanted;
        phase = where;
        origin = device.getPosition();
        width = w;
        height = h;
        stripRows = rows;
        strips.clear();
        for (int y = 0; y < h; y += rows) strips.emplace_back (juce::Image::ARGB, w, juce::jmin (rows, h - y), true);
        plain.reset (new juce::uint32[(size_t) w * (size_t) h]);       // (filled in where it is needed)
        blocks.assign ((size_t) ((w + blockWidth - 1) / blockWidth), {});
        for (auto* v : { &post, &pre, &gain, &change, &upper, &lower, &softPost, &softPre, &softUpper, &softLower, &edge, &line, &alpha, &select, &open, &zoneAlpha,
                         &fill.r, &fill.g, &fill.b, &fill.a, &zone.r, &zone.g, &zone.b, &zone.a, &lineAlpha, &gainAlpha })
            v->assign ((size_t) w, 0.0f);
        for (auto* v : { &lineInk, &gainInk, &zoneInk, &flatInk }) v->assign ((size_t) w, 0u);
        dots.clear();
        edges.clear();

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
        for (auto* v : { &rowFade, &edgeFade, &levelFade, &preAlpha }) v->assign ((size_t) h, 0.0f);
        for (int y = 0; y < h; ++y)
        {
            const float py = ((float) (origin.y + y) + 0.5f - phase.y) / scale;
            rowFade[(size_t) y] = clamp01 ((levelFadeTo - py) / (levelFadeTo - levelFadeFrom));
            const float along = (py - edgeTop) / (edgeBottom - edgeTop);
            edgeFade[(size_t) y] = juce::jmax (0.0f, along < 0.12f ? 0.34f * along / 0.12f : along < 0.8f ? juce::jmap (along, 0.12f, 0.8f, 0.34f, 0.2f) : 0.2f * (1.0f - along) / 0.2f);
        }
        shownSpectrum = -1.0f;
        look (everything);
        for (auto& b : blocks) { b.waiting = { 0, h }; b.tinted = true; b.plainFrom = h; }
    }
    render();
}

void BandRaster::draw (juce::Graphics& g, const juce::Component& owner)
{
    prepare (g, owner);
    const auto clip = g.getClipBounds().toFloat();
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::translation ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
    g.setOpacity (1.0f);
    for (int i = 0, y = 0; i < (int) strips.size(); ++i, y += stripRows)
        if (fromImageY (y) < clip.getBottom() && fromImageY (y + stripRows) > clip.getY()) g.drawImageAt (strips[(size_t) i], 0, y);
}

void BandRaster::drawSoft (juce::Graphics& g, const juce::Component& owner)
{
    // the picture as the window has it: how finely what is blurred here has been drawn makes no difference
    if (strips.empty()) prepare (g, owner);
    else render();

    // blocks of about 4 px, only those in the clip
    const int f = juce::jmax (2, juce::roundToInt (4.0f * scale));
    const auto clip = (g.getClipBounds().toFloat() * scale + phase).getSmallestIntegerContainer().translated (-origin.x, -origin.y);
    const int bx0 = juce::jmax (0, clip.getX() / f - 1), by0 = juce::jmax (0, clip.getY() / f - 1);
    const int bx1 = juce::jmin (width / f, clip.getRight() / f + 2), by1 = juce::jmin (height / f, clip.getBottom() / f + 2);
    if (bx1 <= bx0 || by1 <= by0) return;

    juce::Image reduced (juce::Image::ARGB, bx1 - bx0, by1 - by0, false, juce::SoftwareImageType());
    {
        std::unique_ptr<juce::Image::BitmapData> src;
        int from = -1;
        juce::Image::BitmapData dst (reduced, juce::Image::BitmapData::writeOnly);
        std::vector<juce::uint32> sums ((size_t) (bx1 - bx0) * 4);
        const auto area = (juce::uint32) (f * f);
        for (int by = by0; by < by1; ++by)
        {
            std::fill (sums.begin(), sums.end(), 0u);
            for (int y = by * f; y < (by + 1) * f; ++y)
            {
                if (const int strip = y / stripRows; strip != from)
                {
                    from = strip;
                    src = std::make_unique<juce::Image::BitmapData> (strips[(size_t) strip], juce::Image::BitmapData::readOnly);
                }
                const auto* p = src->getPixelPointer (bx0 * f, y - from * stripRows);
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
juce::Range<float> BandRaster::update (int what)
{
    if (strips.empty()) return { 0.0f, bottom };       // (then the first drawing looks at everything)
    look (what);
    Rows all;
    for (const auto& b : blocks) all.include (b.waiting);
    return all.isEmpty() ? juce::Range<float>() : juce::Range<float> (fromImageY (all.from), fromImageY (all.to));
}

void BandRaster::look (int what)
{
    const int numBlocks = (int) blocks.size();
    const bool fresh = shownSpectrum < 0.0f;
    changes.assign (blocks.size(), { fresh, fresh, fresh, fresh, {} });

    // a new value for every pixel column; the blocks where it is another one than before are marked
    auto sample = [this] (auto& out, bool Changes::* mark, auto&& valueAt)
    {
        for (size_t b = 0, x = 0; b < changes.size(); ++b)
        {
            bool other = false;
            for (const size_t end = juce::jmin (out.size(), x + (size_t) blockWidth); x < end; ++x)
            {
                const auto v = valueAt (taps[x]);
                other |= ! juce::exactlyEqual (v, out[x]);
                out[x] = v;
            }
            if (other) changes[b].*mark = true;
        }
    };
    auto curve = [this] (const Row& in)
    {
        return [this, &in] (const Tap& t)
        {
            const float* p = in.data() + t.i;
            const float before = t.i > 0 ? p[-1] : p[0], after = t.i + 2 < kGrid ? p[2] : p[1];
            return toImageY (t.w[0] * before + t.w[1] * p[0] + t.w[2] * p[1] + t.w[3] * after);
        };
    };
    auto flat = [] (const Row& in) { return [&in] (const Tap& t) { return in[(size_t) t.i]; }; };
    auto ink = [] (const Ink& in) { return [&in] (const Tap& t) { const auto i = (size_t) t.i; return pack (in.r[i], in.g[i], in.b[i]); }; };
    // a steep edge crosses several rows within one column: spread it over as many
    auto soften = [w = width] (const std::vector<float>& y, std::vector<float>& s)
    {
        auto at = [w, &y] (int x) { return y[(size_t) juce::jlimit (0, w - 1, x)]; };
        auto softness = [] (float before, float after) { return 1.0f / juce::jmax (1.0f, 0.5f * std::abs (after - before)); };
        s[0] = softness (at (0), at (1));
        s[(size_t) w - 1] = softness (at (w - 2), at (w - 1));
        const float* v = y.data();
        for (int x = 1; x < w - 1; ++x) s[(size_t) x] = softness (v[x - 1], v[x + 1]);
    };

    if ((what & (levels | bands)) != 0 && ! (juce::exactlyEqual (scene.spectrum, shownSpectrum) && juce::exactlyEqual (scene.preLine, shownPreLine)))
    {
        shownSpectrum = scene.spectrum;
        shownPreLine = scene.preLine;
        const float greyTop = toImageY (165.0f), greyBottom = toImageY (469.0f);
        for (int y = 0; y < height; ++y)
        {
            const float fade = levelFade[(size_t) y] = rowFade[(size_t) y] * scene.spectrum;
            preAlpha[(size_t) y] = 0.42f * fade * scene.preLine * juce::jmap (clamp01 (((float) y + 0.5f - greyTop) / (greyBottom - greyTop)), 0.34f, 0.05f);
        }
        for (auto& c : changes) c.tint = true;
    }
    if ((what & levels) != 0)
    {
        sample (post, &Changes::levels, curve (scene.post));
        sample (pre, &Changes::levels, curve (scene.pre));
        soften (post, softPost);
        soften (pre, softPre);
    }
    if ((what & bands) != 0)
    {
        sample (fill.r, &Changes::tint, flat (scene.fill.r));
        sample (fill.g, &Changes::tint, flat (scene.fill.g));
        sample (fill.b, &Changes::tint, flat (scene.fill.b));
        sample (fill.a, &Changes::tint, flat (scene.fill.a));
        sample (lineInk, &Changes::tint, ink (scene.line));
        sample (lineAlpha, &Changes::tint, flat (scene.line.a));
        sample (gain, &Changes::line, curve (scene.gain));
        sample (gainInk, &Changes::line, ink (scene.gainLine));
        sample (gainAlpha, &Changes::line, flat (scene.gainLine.a));
        sample (zone.r, &Changes::shape, flat (scene.zone.r));
        sample (zone.g, &Changes::shape, flat (scene.zone.g));
        sample (zone.b, &Changes::shape, flat (scene.zone.b));
        sample (zone.a, &Changes::shape, flat (scene.zone.a));
        sample (select, &Changes::shape, flat (scene.select));
        sample (zoneInk, &Changes::shape, ink (scene.zone));
    }
    if ((what & (bands | liveChange)) != 0)
    {
        sample (change, &Changes::shape, curve (scene.change));
        for (size_t x = 0; x < upper.size(); ++x)
        {
            upper[x] = juce::jmin (gain[x], change[x]);
            lower[x] = juce::jmax (gain[x], change[x]);
            // the shape's lines begin where it has opened a little; no gain change = no second line along the gain line
            open[x] = clamp01 ((lower[x] - upper[x]) / (3.0f * scale)) * zone.a[x];
            zoneAlpha[x] = open[x] * (0.12f + 0.08f * select[x]);
        }
        soften (upper, softUpper);
        soften (lower, softLower);
    }

    if ((what & bands) != 0 && ! (same (dots, scene.dots) && same (edges, scene.edges)))
    {
        dots = scene.dots;
        edges = scene.edges;
        for (size_t b = 0; b < blocks.size(); ++b)
        {
            changes[b].rows.include (blocks[b].front);
            blocks[b].front = {};
        }
        auto cover = [this] (juce::Rectangle<int> r)
        {
            if (! r.isEmpty())
                for (int b = r.getX() / blockWidth; b <= (r.getRight() - 1) / blockWidth; ++b) blocks[(size_t) b].front.include ({ r.getY(), r.getBottom() });
        };
        for (const auto& d : dots) cover (placeOf (d));
        for (const auto& e : edges) cover (placeOf (e));
        for (size_t b = 0; b < blocks.size(); ++b) changes[b].rows.include (blocks[b].front);
    }

    const Rows glassRows { (int) std::floor (toImageY (behindGlass.getY())), (int) std::ceil (toImageY (behindGlass.getBottom())) };
    bool glassChanged = false;
    for (int b = 0; b < numBlocks; ++b)
    {
        auto& block = blocks[(size_t) b];
        auto& found = changes[(size_t) b];
        const int x0 = b * blockWidth, n = juce::jmin (blockWidth, width - x0);
        // (a line's edge in one column depends on the columns beside it)
        auto here = [&] (bool Changes::* mark)
        {
            return found.*mark || (b > 0 && changes[(size_t) b - 1].*mark) || (b + 1 < numBlocks && changes[(size_t) b + 1].*mark);
        };
        auto place = [&found] (Rows& known, Rows now)
        {
            found.rows.include (known);
            found.rows.include (now);
            known = now;
        };
        if (found.tint || here (&Changes::levels))
        {
            // Also what lies between the old rows and the new ones changes: from fill to nothing or back. (Rows below the
            // picture count too: curves that sink out of it leave nothing behind.)
            const auto before = block.levels;
            block.levels = levelRows (x0, n);
            found.rows.include ({ juce::jmin (before.from, block.levels.from), found.tint ? height : juce::jmax (before.to, block.levels.to) });
            if (found.tint)
            {
                block.tinted = true;
                block.plainFrom = height;
            }
        }
        if (here (&Changes::shape) || here (&Changes::line)) place (block.shape, shapeRows (x0, n));
        if (here (&Changes::line)) place (block.line, lineRows (x0, n));
        block.waiting.include (found.rows);
        glassChanged = glassChanged || (found.rows.meets (glassRows) && (float) x0 < toImageX (behindGlass.getRight()) && (float) (x0 + n) > toImageX (behindGlass.getX()));
    }
    if (glassChanged) ++glassVersion;
}

BandRaster::Rows BandRaster::rowsAround (float first, float last) const noexcept
{
    return { juce::jlimit (0, height, (int) std::floor (first)), juce::jlimit (0, height, (int) std::ceil (last) + 1) };
}

BandRaster::Rows BandRaster::levelRows (int x0, int n) const
{
    if (shownSpectrum <= 0.004f) return { height, height };
    const Around a (post, x0, n), b (pre, x0, n);
    float first = 1.0e6f, whole = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float softA = 0.5f / softPost[(size_t) (x0 + i)], softB = 0.5f / softPre[(size_t) (x0 + i)];
        first = juce::jmin (first, juce::jmin (a[i] - softA, b[i] - softB));
        whole = juce::jmax (whole, juce::jmax (a[i] + softA, b[i] + softB));
    }
    float highest = 1.0e6f, lowestA = 0.0f, lowestB = 0.0f;
    for (int i = -2; i < n + 2; ++i)
    {
        highest = juce::jmin (highest, juce::jmin (a[i], b[i]));
        lowestA = juce::jmax (lowestA, a[i]);
        lowestB = juce::jmax (lowestB, b[i]);
    }
    const float beside = 0.5f * levelLine * scale + 0.5f, end = toImageY (levelFadeTo);
    const float lastThread = juce::jmax (lowestA, lowestA + (end - lowestA) * threadStep * (float) std::size (levelThreads));
    return rowsAround (juce::jmin (first, highest - beside), juce::jmax (whole, juce::jmax (lastThread, lowestB) + beside));
}

BandRaster::Rows BandRaster::shapeRows (int x0, int n) const
{
    float first = 1.0e6f, last = -1.0e6f;
    for (auto x = (size_t) x0; x < (size_t) (x0 + n); ++x)
        if (open[x] > 0.0f)
        {
            first = juce::jmin (first, upper[x] - 0.5f / softUpper[x]);
            last = juce::jmax (last, lower[x] + 0.5f / softLower[x]);
        }
    if (first > last) return {};
    const Around a (upper, x0, n), b (lower, x0, n);
    const float beside = 0.5f * changeLineSelected * scale + 0.5f;
    for (int i = -2; i < n + 2; ++i)
    {
        first = juce::jmin (first, a[i] - beside);
        last = juce::jmax (last, b[i] + beside);
    }
    return rowsAround (first, last);
}

BandRaster::Rows BandRaster::lineRows (int x0, int n) const
{
    const Around y (gain, x0, n);
    const int reach = (int) std::ceil (0.5f * gainShade * scale);
    const float beside = 0.5f * gainShade * scale + 0.5f;
    float first = 1.0e6f, last = -1.0e6f;
    for (int i = -reach; i < n + reach; ++i)
    {
        first = juce::jmin (first, y[i] - beside);
        last = juce::jmax (last, y[i] + beside);
    }
    return rowsAround (first, last);
}

//==============================================================================
template <int N>
void BandRaster::strokeColumns (const Line& l, Rows clip, int x, const float* yc, const float* up, const float* down, const float* perRow) const
{
    juce::uint32 inkOdd[N], inkEven[N];
    float most[N], lo[N], hi[N], strongest = 0.0f;
    int row = clip.to, last = clip.from - 1;
    for (int i = 0; i < N; ++i)
    {
        inkOdd[i] = l.ink[x + i] & oddBytes;
        inkEven[i] = (l.ink[x + i] >> 8) & oddBytes;
        const float opacity = l.strength * l.alpha[x + i];
        const float seen = opacity * (l.fades ? rowFade[(size_t) juce::jlimit (0, height - 1, (int) yc[i])] : 1.0f);
        most[i] = seen < 0.004f ? 0.0f : 256.0f * opacity;
        strongest = juce::jmax (strongest, most[i]);
        lo[i] = up[i] - l.outside;
        hi[i] = down[i] + l.outside;
        const float reach = l.outside / perRow[i];
        row = juce::jmin (row, (int) juce::jmax (lo[i], yc[i] - reach));
        last = juce::jmax (last, (int) juce::jmin (hi[i], yc[i] + reach));
    }
    if (strongest <= 0.0f) return;
    row = juce::jmax (row, clip.from);
    last = juce::jmin (last, clip.to - 1);
    auto* const* rows = rowStart.data();
    for (; row <= last; ++row)
    {
        auto* px = rows[row] + x;
        const float yy = (float) row + 0.5f, fade = l.fades ? rowFade[(size_t) row] : 1.0f;
        for (int i = 0; i < N; ++i)      // (no cover leaves a pixel as it is)
        {
            const float cover = juce::jmin (juce::jmin (l.full, l.outside - std::abs (yy - yc[i]) * perRow[i]), juce::jmin (yy - lo[i], hi[i] - yy));
            blend (px[i], inkOdd[i], inkEven[i], (juce::uint32) (int) (most[i] * (juce::jmax (0.0f, cover) * fade) + 0.5f));
        }
    }
}

/** Draws a line given as one y per pixel column, in the blocks that are to be drawn again there. `a` = its opacity per column,
    times `strength`. */
void BandRaster::stroke (Rows Block::* where, const std::vector<float>& y, float lineWidth, const std::vector<juce::uint32>& ink,
                         const std::vector<float>& a, float strength, bool fades) const
{
    const float half = 0.5f * lineWidth * scale;
    const int beside = (int) std::ceil (half);
    const Line l { ink.data(), a.data(), strength, half + 0.5f, juce::jmin (1.0f, 2.0f * half), fades };
    for (int b = 0, x0 = 0; x0 < width; ++b, x0 += blockWidth)
    {
        const auto& block = blocks[(size_t) b];
        if (! block.waiting.meets (block.*where)) continue;

        // The distance from the line is measured across its slope (`across` = px across per row); but it reaches no further up
        // or down than the line itself does within its own width to both sides, so peaks stay peaks.
        const int n = juce::jmin (blockWidth, width - x0);
        const Around mid (y, x0, n);
        float up[blockWidth], down[blockWidth], across[blockWidth];
        for (int i = 0; i < n; ++i) up[i] = down[i] = mid[i];
        for (int k = 1; k <= beside; ++k)
            for (int i = 0; i < n; ++i)
            {
                up[i] = juce::jmin (up[i], juce::jmin (mid[i - k], mid[i + k]));
                down[i] = juce::jmax (down[i], juce::jmax (mid[i - k], mid[i + k]));
            }
        for (int i = 0; i < n; ++i)
        {
            const float slope = 0.5f * (mid[i + 1] - mid[i - 1]);
            across[i] = 1.0f / std::sqrt (1.0f + slope * slope);
        }
        if (x0 == 0 && n > 1) across[0] = across[1];
        if (x0 + n == width && n > 1) across[n - 1] = across[n - 2];

        int i = 0;
        for (; i + 4 <= n; i += 4) strokeColumns<4> (l, block.waiting, x0 + i, mid.p + i, up + i, down + i, across + i);
        for (; i < n; ++i) strokeColumns<1> (l, block.waiting, x0 + i, mid.p + i, up + i, down + i, across + i);
    }
}

namespace
{
    struct Dash { float x, y, halfLength, radius, reach; };
    Dash dashAt (float x, float y, float scale) { const float half = 0.4f * scale, radius = 0.48f * scale; return { x, y, half, radius, half + radius + 0.5f }; }
}

juce::Rectangle<int> BandRaster::placeOf (const Scene::Dot& d) const
{
    const auto p = dashAt (toImageX (d.x), toImageY (d.y), scale);
    return juce::Rectangle<int>::leftTopRightBottom ((int) std::floor (p.x - p.reach), (int) std::floor (p.y - p.reach), (int) std::ceil (p.x + p.reach) + 1, (int) std::ceil (p.y + p.reach) + 1)
               .getIntersection ({ width, height });
}

juce::Rectangle<int> BandRaster::placeOf (const Scene::Edge& e) const
{
    return juce::Rectangle<int>::leftTopRightBottom ((int) std::floor (toImageX (e.x - 0.48f)), (int) std::floor (toImageY (edgeTop)),
                                                     (int) std::ceil (toImageX (e.x + 0.48f)), (int) std::ceil (toImageY (edgeBottom))).getIntersection ({ width, height });
}

/** A short dash with round ends. */
void BandRaster::splat (const Scene::Dot& d) const
{
    const auto r = placeOf (d);
    if (r.isEmpty()) return;
    const auto p = dashAt (toImageX (d.x), toImageY (d.y), scale);
    const float most = 256.0f * d.alpha * edge[(size_t) juce::jlimit (0, width - 1, (int) p.x)];
    for (int x = r.getX(); x < r.getRight(); ++x)
    {
        const auto rows = blocks[(size_t) (x / blockWidth)].waiting;
        for (int y = juce::jmax (r.getY(), rows.from); y < juce::jmin (r.getBottom(), rows.to); ++y)
        {
            const float px = (float) x + 0.5f - p.x, py = (float) y + 0.5f - p.y;
            const float along = juce::jlimit (-p.halfLength, p.halfLength, px * d.dx + py * d.dy);
            const float cover = clamp01 (p.radius + 0.5f - std::hypot (px - along * d.dx, py - along * d.dy));
            if (cover > 0.0f) blend (rowStart[(size_t) y][x], d.argb, (juce::uint32) (most * cover + 0.5f));
        }
    }
}

/** A fine vertical line that fades out at both ends. */
void BandRaster::upright (const Scene::Edge& e) const
{
    const auto r = placeOf (e);
    const float x0 = toImageX (e.x - 0.48f), x1 = toImageX (e.x + 0.48f);
    const auto ink = st::Theme::get().curve.getARGB() | 0xff000000u;
    for (int x = r.getX(); x < r.getRight(); ++x)
    {
        const float most = 256.0f * e.alpha * (juce::jmin (x1, (float) x + 1.0f) - juce::jmax (x0, (float) x));
        const auto rows = blocks[(size_t) (x / blockWidth)].waiting;
        for (int y = juce::jmax (r.getY(), rows.from); y < juce::jmin (r.getBottom(), rows.to); ++y)
            if (const auto a = (juce::uint32) (juce::jmin (256.0f, most * edgeFade[(size_t) y]) + 0.5f); a > 0) blend (rowStart[(size_t) y][x], ink, a);
    }
}

/** The fills of N columns: the level before processing in grey, over it the output in the bands' colours, over that the shapes
    between the gain line and the live gain change. */
template <BandRaster::Fill what, int N>
void BandRaster::fillRows (int x0, int from, int to, bool intoPlain) const
{
    const auto grey = st::Theme::get().textFaint;
    const float gr = grey.getFloatRed(), gg = grey.getFloatGreen(), gb = grey.getFloatBlue();
    struct Curve { float y[N], soft[N]; } out, in, up, lo;
    struct Colour { float r[N], g[N], b[N], a[N]; } f, z;
    float m[N];
    for (int i = 0; i < N; ++i)
    {
        const auto x = (size_t) (x0 + i);
        m[i] = 255.0f * edge[x];
        out.y[i] = post[x];     out.soft[i] = softPost[x];
        in.y[i] = pre[x];       in.soft[i] = softPre[x];
        up.y[i] = upper[x];     up.soft[i] = softUpper[x];
        lo.y[i] = lower[x];     lo.soft[i] = softLower[x];
        f.r[i] = fill.r[x];     f.g[i] = fill.g[x];     f.b[i] = fill.b[x];     f.a[i] = fill.a[x];
        z.r[i] = zone.r[x];     z.g[i] = zone.g[x];     z.b[i] = zone.b[x];     z.a[i] = zoneAlpha[x];
    }
    auto* const* rows = rowStart.data();
    for (int row = from; row < to; ++row)
    {
        auto* px = (intoPlain ? plain.get() + (size_t) row * (size_t) width : rows[row]) + x0;
        const float yy = (float) row + 0.5f, fade = levelFade[(size_t) row], before = preAlpha[(size_t) row];
        for (int i = 0; i < N; ++i)
        {
            float a = 0.0f, r = 0.0f, g = 0.0f, b = 0.0f;
            if constexpr (what != Fill::shape)
            {
                float under = before, over = f.a[i] * fade;
                if constexpr (what != Fill::plainLevels)
                {
                    under *= clamp01 ((yy - in.y[i]) * in.soft[i] + 0.5f);
                    over *= clamp01 ((yy - out.y[i]) * out.soft[i] + 0.5f);
                }
                const float rest = under * (1.0f - over);
                a = over + rest;
                r = f.r[i] * over + gr * rest;
                g = f.g[i] * over + gg * rest;
                b = f.b[i] * over + gb * rest;
            }
            if constexpr (what == Fill::shape || what == Fill::both)
            {
                const float s = (clamp01 ((yy - up.y[i]) * up.soft[i] + 0.5f) - clamp01 ((yy - lo.y[i]) * lo.soft[i] + 0.5f)) * z.a[i], keep = 1.0f - s;
                a = a * keep + s;
                r = r * keep + z.r[i] * s;
                g = g * keep + z.g[i] * s;
                b = b * keep + z.b[i] * s;
            }
            // premultiplied 0xAARRGGBB, JUCE's pixel layout on macOS and Windows
            px[i] = ((juce::uint32) (int) (a * m[i] + 0.5f) << 24) | ((juce::uint32) (int) (r * m[i] + 0.5f) << 16)
                  | ((juce::uint32) (int) (g * m[i] + 0.5f) << 8) | (juce::uint32) (int) (b * m[i] + 0.5f);
        }
    }
}

template <BandRaster::Fill what>
void BandRaster::fillRows (int x0, int n, int from, int to, bool intoPlain) const
{
    int i = 0;
    for (; i + 4 <= n; i += 4) fillRows<what, 4> (x0 + i, from, to, intoPlain);
    for (; i < n; ++i) fillRows<what, 1> (x0 + i, from, to, intoPlain);
}

/** The rows from .. to of some columns of a block. Only where a curve passes every pixel is worked out: above it there is
    nothing, below it what has been there in the frames before. Such stretches are looked for in the whole block first, and
    then in every four columns of what is left. */
void BandRaster::fillColumns (Block& block, int x0, int n, int from, int to)
{
    // where the fills begin, and where they are whole
    float levelsFrom = 1.0e6f, levelsWhole = 0.0f, shapeFrom = 1.0e6f, shapeWhole = 0.0f, shapeEnds = 1.0e6f, shapeTo = 0.0f;
    if (shownSpectrum > 0.004f)
        for (auto x = (size_t) x0; x < (size_t) (x0 + n); ++x)
        {
            const float a = 0.5f / softPost[x], b = 0.5f / softPre[x];
            levelsFrom = juce::jmin (levelsFrom, juce::jmin (post[x] - a, pre[x] - b));
            levelsWhole = juce::jmax (levelsWhole, juce::jmax (post[x] + a, pre[x] + b));
        }
    if (! block.shape.isEmpty())
        for (auto x = (size_t) x0; x < (size_t) (x0 + n); ++x)
        {
            const float a = 0.5f / softUpper[x], b = 0.5f / softLower[x];
            shapeFrom = juce::jmin (shapeFrom, upper[x] - a);
            shapeWhole = juce::jmax (shapeWhole, upper[x] + a);
            shapeEnds = juce::jmin (shapeEnds, lower[x] - b);
            shapeTo = juce::jmax (shapeTo, lower[x] + b);
        }
    auto* const* rows = rowStart.data();
    auto below = [] (float y) { return (int) std::ceil (y); };
    auto above = [] (float y) { return (int) std::floor (y); };
    const Rows levels { above (levelsFrom), below (levelsWhole) }, shape { above (shapeFrom), below (shapeTo) }, solid { below (shapeWhole), above (shapeEnds) };

    for (int y = from, end = to; y < to; y = end, end = to)
    {
        for (const int next : { levels.from, levels.to, shape.from, shape.to, solid.from, solid.to })
            if (next > y) end = juce::jmin (end, next);
        const bool level = y >= levels.from, whole = level && y >= levels.to, shaped = shape.contains (y);
        const auto bytes = (size_t) n * sizeof (juce::uint32);
        if (! level && ! shaped)
        {
            for (int row = y; row < end; ++row)
                if (! block.blank.contains (row)) std::memset (rows[row] + x0, 0, bytes);
        }
        else if (whole && ! shaped && block.tinted)
            fillRows<Fill::plainLevels> (x0, n, y, end, false);
        else if (whole && ! shaped)
        {
            if (block.plainFrom > y)      // (for all of the block)
            {
                const int first = (x0 / blockWidth) * blockWidth;
                fillRows<Fill::plainLevels> (first, juce::jmin (blockWidth, width - first), y, block.plainFrom, true);
                block.plainFrom = y;
            }
            for (int row = y; row < end; ++row) std::memcpy (rows[row] + x0, plain.get() + (size_t) row * (size_t) width + x0, bytes);
        }
        else if (! level && solid.contains (y))
        {
            fillRows<Fill::shape> (x0, n, y, y + 1, false);
            for (int row = y + 1; row < end; ++row) std::memcpy (rows[row] + x0, rows[y] + x0, bytes);
        }
        else if (n > 4)
            for (int i = 0; i < n; i += 4) fillColumns (block, x0 + i, juce::jmin (4, n - i), y, end);
        else if (! shaped) fillRows<Fill::levels> (x0, n, y, end, false);
        else if (! level)  fillRows<Fill::shape> (x0, n, y, end, false);
        else               fillRows<Fill::both> (x0, n, y, end, false);
    }
}

void BandRaster::render()
{
    // only the strips with something new in them are touched: the others are not handed over to the system again
    std::vector<bool> touched (strips.size(), false);
    bool any = false, shapes = false;
    for (const auto& b : blocks)
    {
        if (b.waiting.isEmpty()) continue;
        any = true;
        shapes = shapes || b.waiting.meets (b.shape);
        for (int i = b.waiting.from / stripRows; i <= (b.waiting.to - 1) / stripRows; ++i) touched[(size_t) i] = true;
    }
    if (! any) return;
    std::deque<juce::Image::BitmapData> data;
    rowStart.assign ((size_t) height, nullptr);
    for (size_t i = 0; i < strips.size(); ++i)
        if (touched[i])
        {
            auto& bd = data.emplace_back (strips[i], juce::Image::BitmapData::readWrite);
            for (int y = 0; y < bd.height; ++y) rowStart[i * (size_t) stripRows + (size_t) y] = reinterpret_cast<juce::uint32*> (bd.getLinePointer (y));
        }

    for (int b = 0, x0 = 0; x0 < width; ++b, x0 += blockWidth)
        if (auto& block = blocks[(size_t) b]; ! block.waiting.isEmpty()) fillColumns (block, x0, juce::jmin (blockWidth, width - x0), block.waiting.from, block.waiting.to);

    const auto& t = st::Theme::get();
    const auto columns = (size_t) width;
    if (shownSpectrum > 0.004f)
    {
        if (shownPreLine > 0.004f)
        {
            std::fill (flatInk.begin(), flatInk.end(), t.spectrum.getARGB() | 0xff000000u);
            stroke (&Block::levels, pre, fine, flatInk, edge, 0.3f * shownPreLine * shownSpectrum, true);
        }
        for (size_t x = 0; x < columns; ++x) alpha[x] = lineAlpha[x] * edge[x] * shownSpectrum;
        stroke (&Block::levels, post, levelLine, lineInk, alpha, 0.9f, true);
        const float end = toImageY (levelFadeTo);
        for (int k = 0; k < (int) std::size (levelThreads); ++k)
        {
            const float lean = threadStep * (float) (k + 1);
            for (size_t x = 0; x < columns; ++x) line[x] = post[x] + (end - post[x]) * lean;
            stroke (&Block::levels, line, fine, lineInk, alpha, levelThreads[k], true);
        }
    }

    if (shapes)
    {
        for (size_t x = 0; x < columns; ++x) alpha[x] = open[x] * edge[x] * (0.34f + 0.21f * select[x]);
        for (int k = 1; k < shapeThreads; ++k)
        {
            const float part = (float) k / (float) shapeThreads, strength = 1.0f - (float) k / (float) (shapeThreads + 2);
            for (size_t x = 0; x < columns; ++x) line[x] = change[x] + (gain[x] - change[x]) * part;
            stroke (&Block::shape, line, fine, zoneInk, alpha, strength, false);
        }
        // two passes instead of a width that varies along the line
        for (size_t x = 0; x < columns; ++x) alpha[x] = open[x] * edge[x] * 0.8f * (1.0f - select[x]);
        stroke (&Block::shape, change, changeLine, zoneInk, alpha, 1.0f, false);
        for (size_t x = 0; x < columns; ++x) alpha[x] = open[x] * edge[x] * select[x];
        stroke (&Block::shape, change, changeLineSelected, zoneInk, alpha, 1.0f, false);
    }
    for (const auto& d : dots) splat (d);

    // the gain line on a dark edge, so it stays clear of what lies behind it
    std::fill (flatInk.begin(), flatInk.end(), 0xff000000u);
    for (size_t x = 0; x < columns; ++x) alpha[x] = edge[x] * gainAlpha[x];
    stroke (&Block::line, gain, gainShade, flatInk, edge, 0.5f, false);
    stroke (&Block::line, gain, gainLine, gainInk, alpha, 1.0f, false);
    for (const auto& e : edges) upright (e);

    for (auto& b : blocks)
    {
        b.waiting = {};
        b.tinted = false;
        b.blank = { juce::jmax (b.shape.to, b.line.to, b.front.to), b.levels.from };
    }
}

} // namespace stmb
