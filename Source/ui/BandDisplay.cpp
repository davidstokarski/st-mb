#include "BandDisplay.h"
#include "Style.h"

namespace stmb
{

namespace
{
    using Row = BandRaster::Row;

    // The drawing, in px from the display's top left (it starts right under the header).
    constexpr float plotWidth = BandRaster::plotRight;                          // 20 Hz .. 20 kHz
    constexpr float zeroY = 145.8f, pxPerDb = 9.6f;                             // the gain line
    constexpr float levelTop = 76.8f, levelBottom = 468.8f, levelRange = 72.0f; // the analyser's dB
    constexpr float edgeTop = BandRaster::edgeTop, edgeBottom = BandRaster::edgeBottom;
    constexpr float labelBaseline = 19.4f, listenY = 32.0f;
    constexpr float meterX[] = { 1003.2f, 1011.2f }, meterTop = 33.8f, meterBottom = 437.0f, meterWidth = 4.8f;
    constexpr float meterCentre = 1009.6f, meterRange = 60.0f;
    constexpr float labelMargin = 3.0f, labelRise = 12.5f, labelHeight = 16.0f; // the live numbers: room around them, baseline in it
    constexpr float spriteMargin = 8.0f;                                        // room for a handle's shadow
    constexpr float pillWide = 44.8f, pillHigh = 17.6f;
    constexpr float snapPx = 6.0f;                                              // this close, an edge joins its neighbour's
    const juce::String minusSign = juce::String::fromUTF8 ("\xe2\x88\x92"), dash = juce::String::fromUTF8 (" \xe2\x80\x93 ");

    // points of the analyser: every 3 px, with a few beyond both ends
    constexpr float pointStep = 3.0f, firstPoint = -6.0f;
    constexpr int numPoints = 336;
    juce::uint32 steps (float v) { return (juce::uint32) juce::roundToInt (256.0f * juce::jmax (0.0f, v)); }   // for comparing looks

    const float octavePx = plotWidth / std::log2 (limits::freqMax / limits::freqMin);

    float clamp01 (float v) noexcept { return juce::jlimit (0.0f, 1.0f, v); }
    float ease (float v) noexcept { v = clamp01 (v); return v * v * (3.0f - 2.0f * v); }
    float mix (float a, float b, float t) noexcept { return a + (b - a) * t; }

    /** px from the gain line: even up to `knee`, then bending over `soft` px to both sides into `slope`. */
    float bend (float u, float knee, float soft, float slope) noexcept
    {
        const float t = u - (knee - soft);
        if (t <= 0.0f) return u;
        if (t < 2.0f * soft) return u - (1.0f - slope) * t * t / (4.0f * soft);
        return knee + soft - (1.0f - slope) * soft + slope * (t - 2.0f * soft);
    }
    float limitTo (float v, float most, float soft) noexcept { return v <= most ? v : most + soft * (1.0f - std::exp ((most - v) / soft)); }

    /** "−5.6 dB" with a real minus. */
    juce::String dbText (float db, bool plus = true)
    {
        const float r = std::round (db * 10.0f) * 0.1f;
        return (r < -0.04f ? minusSign : (r > 0.04f && plus ? juce::String ("+") : juce::String())) + juce::String (std::abs (r), 1) + " dB";
    }

    /** Frequency of every px of the curves. */
    const Row& gridHz()
    {
        static const Row hz = []
        {
            Row r {};
            for (size_t x = 0; x < r.size(); ++x) r[x] = limits::freqMin * std::exp2 ((float) x / octavePx);
            return r;
        }();
        return hz;
    }

    float at (const Row& r, float x) noexcept
    {
        x = juce::jlimit (0.0f, (float) BandRaster::kGrid - 1.001f, x);
        const auto i = (size_t) x;
        return mix (r[i], r[i + 1], x - (float) i);
    }

    float levelY (float db) noexcept { return levelTop + (levelBottom - levelTop) * juce::jlimit (-0.1f, 1.12f, -db / levelRange); }

    /** The rows of a live number whose baseline is at y (it is put on whole pixels). */
    juce::Range<float> labelRows (float y) noexcept { return { y - labelRise - 1.0f, y - labelRise + labelHeight + 1.0f }; }
    juce::Range<float> both (juce::Range<float> a, juce::Range<float> b) noexcept { return a.isEmpty() ? b : b.isEmpty() ? a : a.getUnionWith (b); }

    struct Rgb { float r, g, b; explicit Rgb (juce::Colour c) : r (c.getFloatRed()), g (c.getFloatGreen()), b (c.getFloatBlue()) {} };
}

//==============================================================================
float BandDisplay::xForHz (float hz) noexcept { return octavePx * std::log2 (juce::jlimit (limits::freqMin, limits::freqMax, hz) / limits::freqMin); }
float BandDisplay::hzForX (float x) noexcept
{
    return x >= plotWidth - 0.01f ? limits::freqMax : (x <= 0.01f ? limits::freqMin : limits::freqMin * std::exp2 (x / octavePx));
}

float BandDisplay::yForDb (float db) noexcept
{
    // up: 24 dB just clear the frequency labels; down: 36 dB of range end above the panel
    const float u = std::abs (db) * pxPerDb;
    return db >= 0.0f ? zeroY - limitTo (bend (u, 62.0f, 45.0f, 0.28f), 110.0f, 9.0f)
                      : zeroY + limitTo (bend (u, 155.0f, 45.0f, 0.5f), 330.0f, 20.0f);
}

float BandDisplay::dbForY (float y) noexcept
{
    float lo = -100.0f, hi = 60.0f;
    for (int i = 0; i < 28; ++i)
    {
        const float m = 0.5f * (lo + hi);
        if (yForDb (m) > y) lo = m; else hi = m;
    }
    return 0.5f * (lo + hi);
}

BandDisplay::BandDisplay (StMbProcessor& p) : proc (p), actions (p)
{
    st::SpectrumAnalyzerOptions o;
    o.numDisplayPoints = numPoints;
    o.minHz = limits::freqMin * std::exp2 (firstPoint / octavePx);
    o.maxHz = limits::freqMin * std::exp2 ((firstPoint + pointStep * (float) (numPoints - 1)) / octavePx);
    o.smoothingPasses = 6;
    preSpectrum = std::make_unique<st::SpectrumAnalyzer> (proc.preAnalyzer, o);
    postSpectrum = std::make_unique<st::SpectrumAnalyzer> (proc.postAnalyzer, o);
    above.fill (-1);
    below.fill (-1);
    spectrumAmount.snap (1.0f);
    preAmount.snap (1.0f);
    slopeChange.snap (1.0f);
    setWantsKeyboardFocus (true);
    setAnalyzerMode (analyzerMode);
}

void BandDisplay::setSelectedBand (int b)
{
    selected = b;
    repaint();
}

void BandDisplay::setAnalyzerMode (AnalyzerMode m)
{
    analyzerMode = m;
    proc.preAnalyzer.setActive (m == AnalyzerMode::pre || m == AnalyzerMode::prePost);
    proc.postAnalyzer.setActive (m == AnalyzerMode::post || m == AnalyzerMode::prePost);
}

void BandDisplay::showStill (std::unique_ptr<Still> s)
{
    still = std::move (s);
    for (auto& v : bands) v.weightKey.fill (-1.0f);
    settle();
}

void BandDisplay::settle()
{
    ready = false;
    tick (1.0 / 60.0);
}

//==============================================================================
void BandDisplay::tick (double dt)
{
    const double motion = ready ? dt : 10.0;      // the first frame shows everything in place
    const bool moved = readBands (motion), levels = updateSpectrum (dt), change = updateChange (motion);
    if (levels) buildLevels();
    if (moved) buildGain();
    if (moved || change) buildChange();
    const int what = moved ? BandRaster::everything : (levels ? BandRaster::levels : 0) | (change ? BandRaster::liveChange : 0);
    auto rows = what != 0 ? raster.update (what) : juce::Range<float>();

    bool over = updatePlus (motion);
    rows = both (rows, updateReadouts (motion));
    over = updateListen (motion) || over;
    over = placeBubble() || over;
    over = bubble.tick (motion, 16.0f) || over;
    ready = true;
    updateMeter (dt);

    // while music plays only the rows are painted in which something moves
    if (moved || over) rows = { 0.0f, BandRaster::bottom };
    if (! rows.isEmpty())
        repaint (juce::Rectangle<float> (0.0f, rows.getStart(), BandRaster::right, rows.getLength()).getSmallestIntegerContainer());
}

bool BandDisplay::readBands (double dt)
{
    bool moved = ! ready, anySolo = false, gone = false;
    for (int b = 0; b < kMaxBands; ++b) { const auto s = proc.getBandSettings (b); anySolo = anySolo || (s.used && s.solo); }
    if (proc.getSlope() != slope)
    {
        slopeBefore = slope;
        slope = proc.getSlope();
        slopeChange.snap (0.0f);
        slopeChange.setTarget (1.0f);
    }
    moved = slopeChange.tick (dt, 12.0f) || moved;

    const bool dragging = drag != Drag::none;
    for (int b = 0; b < kMaxBands; ++b)
    {
        auto& v = bands[(size_t) b];
        const auto s = proc.getBandSettings (b);
        if (s.used || ! v.s.used) v.s = s;        // a band that goes keeps its last looks
        else v.s.used = false;
        if (! s.used && selected == b) gone = true;

        v.presence.setTarget (s.used ? 1.0f : 0.0f);
        if (s.used)
        {
            const bool fresh = v.presence.current < 0.01f;
            auto aim = [fresh] (st::Animated& a, float t) { if (fresh) a.snap (t); else a.setTarget (t); };
            aim (v.low, xForHz (s.lowHz));
            aim (v.high, xForHz (s.highHz));
            aim (v.openLow, s.lowHz <= limits::freqMin ? 1.0f : 0.0f);
            aim (v.openHigh, s.highHz >= limits::freqMax ? 1.0f : 0.0f);
            aim (v.gain, s.gainDb);
            aim (v.range, s.mode == (int) Mode::compress || s.mode == (int) Mode::expand ? -s.rangeDb : s.rangeDb);
            aim (v.off, s.bypass || s.mute || (anySolo && ! s.solo) ? 1.0f : 0.0f);
            if (fresh) { v.select.snap (0.0f); v.change.snap (0.0f); v.readout.snap (0.0f); v.readoutY.snap (zeroY + 22.5f); moved = true; }
        }
        v.select.setTarget (b == selected && s.used ? 1.0f : 0.0f);
        v.hover.setTarget (hover.band == b && (hover.target == Target::pill || hover.target == Target::body) && ! dragging ? 1.0f : 0.0f);

        auto over = [&] (Target t) { return hover.band == b && hover.target == t ? 1.0f : 0.0f; };
        v.lowLit.setTarget (over (Target::edgeLow));
        v.jointLit.setTarget (over (Target::joint));
        v.highLit.setTarget (juce::jmax (over (Target::edgeHigh), over (Target::joint)));

        const float place = dragging ? 90.0f : 18.0f;
        for (auto [a, speed] : { std::pair { &v.presence, 14.0f }, { &v.low, place }, { &v.high, place }, { &v.openLow, 14.0f }, { &v.openHigh, 14.0f },
                                 { &v.gain, place }, { &v.range, dragging ? 60.0f : 22.0f }, { &v.off, 14.0f }, { &v.select, 12.0f }, { &v.hover, 16.0f },
                                 { &v.lowLit, 18.0f }, { &v.highLit, 18.0f }, { &v.jointLit, 18.0f } })
            moved = a->tick (dt, speed) || moved || (! ready);
    }
    if (gone && ready)
    {
        selected = -1;
        if (onSelectionChanged) onSelectionChanged (-1);
    }
    updateOrder();
    for (int b = 0; b < kMaxBands; ++b)
    {
        // where two bands touch there is a button, if both leave room for it
        const int over = above[(size_t) b];
        const bool room = over >= 0 && juce::jmin (widthOf (b), widthOf (over)) > 38.0f;
        const bool pointedAt = (hover.target == Target::joint || hover.target == Target::edgeHigh) && hover.band == b;
        auto& j = joint[(size_t) b];
        j.setTarget (over >= 0 && (room || pointedAt) ? 1.0f : 0.0f);
        moved = j.tick (dt, 16.0f) || moved;
        auto& v = bands[(size_t) b];
        v.gripLowShown.setTarget (below[(size_t) b] < 0 ? 1.0f : 0.0f);
        v.gripHighShown.setTarget (over < 0 ? 1.0f : 0.0f);
        moved = v.gripLowShown.tick (dt, 16.0f) || moved;
        moved = v.gripHighShown.tick (dt, 16.0f) || moved;
    }
    if (! moved) return false;
    for (int b : order) updateWeights (bands[(size_t) b]);
    buildColours();
    return true;
}

void BandDisplay::updateOrder()
{
    order.clear();
    for (int b = 0; b < kMaxBands; ++b) if (bands[(size_t) b].visible()) order.push_back (b);
    std::stable_sort (order.begin(), order.end(), [this] (int a, int b) { return bands[(size_t) a].centre() < bands[(size_t) b].centre(); });

    above.fill (-1);
    below.fill (-1);
    for (int b : order)
        for (int up : order)
        {
            const auto &lower = bands[(size_t) b].s, &upper = bands[(size_t) up].s;
            if (b != up && lower.used && upper.used && above[(size_t) b] < 0 && below[(size_t) up] < 0 && lower.highHz < limits::freqMax
                && BandActions::sameEdge (lower.highHz, upper.lowHz)) { above[(size_t) b] = up; below[(size_t) up] = b; }
        }

    for (size_t i = 0; i < order.size(); ++i)
    {
        const auto here = (size_t) order[i];
        auto border = [&] (int left, int right) { return 0.5f * (bands[(size_t) left].high.current + bands[(size_t) right].low.current); };
        const float start = i == 0 ? 0.0f : border (order[i - 1], order[i]);
        const float end = i + 1 == order.size() ? (float) BandRaster::kGrid : border (order[i], order[i + 1]);
        territory[here] = { start, juce::jmax (start, end) };
    }
}

void BandDisplay::updateWeights (Shown& v)
{
    const std::array<float, 6> key { v.low.current, v.high.current, v.openLow.current, v.openHigh.current, (float) (int) slope, slopeChange.current };
    if (key == v.weightKey) return;
    v.weightKey = key;

    // While a side opens or closes at the window's end, or the slope changes, both shapes are mixed.
    const float lo = juce::jmax (limits::freqMin * 1.0001f, hzForX (v.low.current)), hi = juce::jmin (limits::freqMax * 0.9999f, hzForX (v.high.current));
    if (still != nullptr && still->edgePx > 0.0f)
    {
        for (size_t x = 0; x < v.weight.size(); ++x)
            v.weight[x] = 1.0f / ((1.0f + std::exp ((v.low.current - (float) x) / still->edgePx)) * (1.0f + std::exp (((float) x - v.high.current) / still->edgePx)));
        return;
    }
    v.weight.fill (0.0f);
    const auto& hz = gridHz();
    for (int k = 0; k < 8; ++k)
    {
        const float share = ((k & 1) != 0 ? v.openLow.current : 1.0f - v.openLow.current) * ((k & 2) != 0 ? v.openHigh.current : 1.0f - v.openHigh.current)
                          * ((k & 4) != 0 ? 1.0f - slopeChange.current : slopeChange.current);
        if (share <= 0.0f) continue;
        for (size_t x = 0; x < v.weight.size(); ++x)
            v.weight[x] += share * bandWeight (hz[x], (k & 1) != 0 ? limits::freqMin : lo, (k & 2) != 0 ? limits::freqMax : hi, (k & 4) != 0 ? slopeBefore : slope);
    }
}

juce::Colour BandDisplay::inkOf (int b) const
{
    return bandColour (b).interpolatedWith (st::Theme::get().textFaint, bands[(size_t) b].off.current);
}

void BandDisplay::buildColours()
{
    const auto& t = st::Theme::get();
    auto& s = raster.scene;
    auto flat = [] (BandRaster::Ink& ink, juce::Colour c, float a)
    {
        const Rgb k (c);
        ink.r.fill (k.r);
        ink.g.fill (k.g);
        ink.b.fill (k.b);
        ink.a.fill (a);
    };
    flat (s.fill, t.textFaint, 0.2f);
    flat (s.line, t.spectrum, 0.5f);
    flat (s.gainLine, t.curve, 0.8f);
    flat (s.zone, juce::Colours::black, 0.0f);
    s.select.fill (0.0f);
    Row zoneShare {};

    for (int b : order)
    {
        const auto& v = bands[(size_t) b];
        const Rgb ink (inkOf (b));
        const float sel = v.select.current, on = 1.0f - v.off.current;
        const float fillAlpha = mix (0.2f, mix (0.34f, 0.5f, sel), on), lineAlpha = mix (0.5f, mix (0.85f, 1.0f, sel), mix (0.3f, 1.0f, on)), gainAlpha = mix (0.75f, 1.0f, on);
        const float lo = v.low.current - 1000.0f * v.openLow.current, hi = v.high.current + 1000.0f * v.openHigh.current;

        // the colours pass softly from the band to the grey around it
        constexpr float soft = 4.0f;
        const int from = juce::jmax (0, (int) (lo - 7.0f * soft)), to = juce::jmin (BandRaster::kGrid, (int) (hi + 7.0f * soft));
        for (int x = from; x < to; ++x)
        {
            const auto i = (size_t) x;
            const float w = v.presence.current / ((1.0f + std::exp ((lo - (float) x) / soft)) * (1.0f + std::exp (((float) x - hi) / soft)));
            auto tint = [&] (BandRaster::Ink& k, float alpha)
            {
                k.r[i] = mix (k.r[i], ink.r, w);
                k.g[i] = mix (k.g[i], ink.g, w);
                k.b[i] = mix (k.b[i], ink.b, w);
                k.a[i] = mix (k.a[i], alpha, w);
            };
            tint (s.fill, fillAlpha);
            tint (s.line, lineAlpha);
            tint (s.gainLine, gainAlpha);
        }

        // What happens to the level is drawn in the colour of the band whose stretch it is. Between two bands the colours
        // pass over the whole gap, at a joined edge over a few px.
        const auto& own = territory[(size_t) b];
        const float passLow = juce::jmax (1.5f, v.low.current - own.getStart()), passHigh = juce::jmax (1.5f, own.getEnd() - v.high.current);
        const bool first = b == order.front(), last = b == order.back();
        auto share = [&] (float x)
        {
            return (first ? 1.0f : ease (0.5f + 0.5f * (x - own.getStart()) / passLow)) * (last ? 1.0f : ease (0.5f + 0.5f * (own.getEnd() - x) / passHigh));
        };
        for (int x = first ? 0 : juce::jmax (0, (int) (own.getStart() - passLow)), end = juce::jmin (BandRaster::kGrid, last ? BandRaster::kGrid : (int) (own.getEnd() + passHigh) + 1); x < end; ++x)
        {
            const auto i = (size_t) x;
            const float w = share ((float) x);
            zoneShare[i] += w;
            s.zone.r[i] += w * ink.r;
            s.zone.g[i] += w * ink.g;
            s.zone.b[i] += w * ink.b;
            s.zone.a[i] += w * v.presence.current * mix (0.6f, 1.0f, on);
            s.select[i] += w * sel;
        }
    }
    for (size_t x = 0; x < zoneShare.size(); ++x)
        if (zoneShare[x] > 0.0f)
            for (auto* r : { &s.zone.r, &s.zone.g, &s.zone.b, &s.zone.a, &s.select }) (*r)[x] = juce::jmin (1.0f, (*r)[x] / zoneShare[x]);
}

bool BandDisplay::updateSpectrum (double dt)
{
    spectrumAmount.setTarget (analyzerMode == AnalyzerMode::off ? 0.0f : 1.0f);
    preAmount.setTarget (analyzerMode == AnalyzerMode::prePost ? 1.0f : 0.0f);
    preOnly.setTarget (analyzerMode == AnalyzerMode::pre ? 1.0f : 0.0f);
    bool changed = ! ready;
    const double motion = ready ? dt : 10.0;
    changed = spectrumAmount.tick (motion, 10.0f) || changed;
    changed = preAmount.tick (motion, 10.0f) || changed;
    changed = preOnly.tick (motion, 10.0f) || changed;

    // the sound has stopped when nothing new arrives: the meters of the engine then keep their last values
    const auto history = proc.postAnalyzer.getHistoryPosition();
    silentFor = history == lastHistory ? silentFor + dt : 0.0;
    lastHistory = history;
    if (still != nullptr) return changed;
    if (analyzerMode == AnalyzerMode::pre || analyzerMode == AnalyzerMode::prePost) changed = preSpectrum->update (dt) || changed;
    if (analyzerMode == AnalyzerMode::post || analyzerMode == AnalyzerMode::prePost) changed = postSpectrum->update (dt) || changed;
    return changed;
}

void BandDisplay::buildLevels()
{
    auto& s = raster.scene;
    s.spectrum = spectrumAmount.current;
    s.preLine = preAmount.current;
    if (still != nullptr)
    {
        for (size_t x = 0; x < s.post.size(); ++x)
        {
            s.pre[x] = levelY (still->preDb[x]);
            s.post[x] = levelY (mix (still->postDb[x], still->preDb[x], preOnly.current));
        }
        return;
    }

    // quadratic B-spline through the analyser's points: one soft line
    const auto &a = preSpectrum->getLevelsDb(), &b = postSpectrum->getLevelsDb();
    for (size_t x = 0; x < s.post.size(); ++x)
    {
        const float p = ((float) x - firstPoint) / pointStep;
        const auto c = (size_t) (p + 0.5f);
        const float t = p - (float) c, w0 = 0.5f * juce::square (0.5f - t), w1 = 0.75f - t * t, w2 = 0.5f * juce::square (0.5f + t);
        auto read = [&] (const std::vector<float>& v)
        {
            auto db = [&] (size_t i) { return juce::jmax (-levelRange * 1.12f, v[i]); };
            return w0 * db (c - 1) + w1 * db (c) + w2 * db (c + 1);
        };
        const float before = preAmount.current > 0.0f || preOnly.current > 0.0f ? read (a) : -200.0f;
        s.pre[x] = levelY (before);
        s.post[x] = levelY (preOnly.current > 0.0f ? mix (read (b), before, preOnly.current) : read (b));
    }
}

bool BandDisplay::updateChange (double dt)
{
    // Follows the meter like the panel's dial does (fast up, slower back), so line, number and dial say the same.
    const bool working = silentFor < 0.25 && proc.apvts.getRawParameterValue (ids::bypass)->load() < 0.5f;
    bool moved = false;
    for (int b = 0; b < kMaxBands; ++b)
    {
        auto& v = bands[(size_t) b];
        float now = 0.0f;
        if (still != nullptr) now = still->gainChangeDb[(size_t) b];
        else if (working) now = proc.getEngine().meters[(size_t) b].gainChangeDb.load (std::memory_order_relaxed);
        if (! v.s.used || ! std::isfinite (now)) now = 0.0f;
        v.change.setTarget (juce::jlimit (-60.0f, 60.0f, now));
        if (std::abs (v.change.target) < 0.005f && std::abs (v.change.current) < 0.005f && v.change.current != 0.0f) { v.change.snap (0.0f); moved = true; }
        moved = v.change.tick (dt, std::abs (v.change.target) > std::abs (v.change.current) ? 1.0f / 0.012f : 1.0f / 0.09f) || moved;
    }
    return moved;
}

/** The gain line: sum over the bands of gain x weight. */
void BandDisplay::buildGain()
{
    Row range {};
    gainDb.fill (0.0f);
    for (int b : order)
    {
        const auto& v = bands[(size_t) b];
        const float g = v.gain.current * v.presence.current, r = v.range.current * v.presence.current;
        for (size_t x = 0; x < gainDb.size(); ++x)
        {
            gainDb[x] += g * v.weight[x];
            range[x] += r * v.weight[x];
        }
    }
    for (size_t x = 0; x < gainDb.size(); ++x)
    {
        raster.scene.gain[x] = yForDb (gainDb[x]);
        rangeY[x] = yForDb (gainDb[x] + range[x]);
    }
    buildDots();
    buildEdges();
}

/** The live gain change, on top of the gain. */
void BandDisplay::buildChange()
{
    Row change {};
    for (int b : order)
    {
        const auto& v = bands[(size_t) b];
        const float c = v.change.current * v.presence.current;
        if (! juce::exactlyEqual (c, 0.0f))
            for (size_t x = 0; x < change.size(); ++x) change[x] += c * v.weight[x];
    }
    auto& s = raster.scene;
    for (size_t x = 0; x < change.size(); ++x) s.change[x] = juce::exactlyEqual (change[x], 0.0f) ? s.gain[x] : yForDb (gainDb[x] + change[x]);
}

void BandDisplay::buildEdges()
{
    auto& edges = raster.scene.edges;
    edges.clear();
    auto add = [&edges] (float x, float a, float lit)
    {
        a *= clamp01 (x / 12.0f) * clamp01 ((plotWidth - x) / 12.0f) * mix (1.0f, 1.8f, lit);
        if (a > 0.01f) edges.push_back ({ x, a });
    };
    for (int b : order)
    {
        const auto& v = bands[(size_t) b];
        if (below[(size_t) b] < 0) add (v.low.current, v.presence.current * (1.0f - v.openLow.current), v.lowLit.current);
        add (v.high.current, v.presence.current * (1.0f - v.openHigh.current), v.highLit.current);
    }
}

/** The dotted line of the range: short dashes at even distances along it, from the middle of each band outwards. */
void BandDisplay::buildDots()
{
    auto& dots = raster.scene.dots;
    dots.clear();
    for (int b : order)
    {
        const auto& v = bands[(size_t) b];
        const float strength = v.presence.current * mix (0.28f, 0.6f, v.select.current) * mix (0.6f, 1.0f, 1.0f - v.off.current) * clamp01 (std::abs (v.range.current));
        if (strength < 0.01f) continue;
        const auto own = territory[(size_t) b];
        const auto ink = inkOf (b).getARGB() | 0xff000000u;
        const float middle = juce::jlimit (0.0f, (float) BandRaster::kGrid - 2.0f, v.centre());
        for (const float way : { -1.0f, 1.0f })
        {
            float x = middle, y = at (rangeY, x), next = 2.4f;      // distance to the next dash
            while (x > juce::jmax (0.0f, own.getStart()) && x < juce::jmin ((float) BandRaster::kGrid - 2.0f, own.getEnd()))
            {
                const float x1 = x + way * 0.5f, y1 = at (rangeY, x1), length = std::hypot (0.5f, y1 - y);
                while (next <= length)
                {
                    const float part = next / length, dx = x + way * 0.5f * part;
                    const float alpha = strength * ease ((at (v.weight, dx) - 0.07f) / 0.1f);
                    if (alpha > 0.01f) dots.push_back ({ dx, mix (y, y1, part), way * 0.5f / length, (y1 - y) / length, alpha, ink });
                    next += 4.8f;
                }
                next -= length;
                x = x1;
                y = y1;
            }
        }
    }
}

float BandDisplay::getLineY (float x) const { return at (raster.scene.gain, x); }

//==============================================================================
bool BandDisplay::hasFreeSlot() const
{
    for (int b = 0; b < kMaxBands; ++b) if (! proc.isBandUsed (b)) return true;
    return false;
}

bool BandDisplay::updatePlus (double dt)
{
    struct Place { int left = -2, right = -2; juce::Range<float> x; } rest, pointed;
    bool none = true;
    if (hasFreeSlot())
    {
        float covered = 0.0f;
        int left = -1;
        auto look = [&] (int right, float until)
        {
            const juce::Range<float> x (covered, juce::jmax (covered, until));
            if (x.getLength() >= 24.0f)
            {
                // at rest only the widest gap has one, and only if it is wide: the window stays calm
                if (x.getLength() > 88.0f && x.getLength() > rest.x.getLength() + 1.0f) rest = { left, right, x };
                if (x.contains (pointer.x) && std::abs (pointer.y - getLineY (pointer.x)) < 60.0f) pointed = { left, right, x };
            }
        };
        for (int b : order)
        {
            const auto& v = bands[(size_t) b];
            if (! v.s.used) continue;
            none = false;
            look (b, v.low.current);
            if (v.high.current > covered) { covered = v.high.current; left = b; }
        }
        look (kMaxBands, plotWidth);
    }

    const bool follows = pointed.left != -2 && drag == Drag::none && (hover.target == Target::empty || hover.target == Target::plus);
    const auto& aim = follows ? pointed : rest;
    bool moved = false;
    if (aim.left != plusGap.left || aim.right != plusGap.right)
    {
        // it fades out here and comes back there
        plus.setTarget (0.0f);
        if (plus.current < 0.02f || ! ready)
        {
            plusGap = { aim.left, aim.right, aim.x };
            plusX.snap (follows ? pointer.x : aim.x.getStart() + 0.5f * aim.x.getLength());
        }
    }
    if (aim.left == plusGap.left && aim.right == plusGap.right)
    {
        plusGap.x = aim.x;
        const bool there = aim.left != -2;
        plus.setTarget (there ? 1.0f : 0.0f);
        const float side = juce::jmin (12.0f, 0.5f * aim.x.getLength());
        if (there) plusX.setTarget (follows ? juce::jlimit (aim.x.getStart() + side, aim.x.getEnd() - side, pointer.x) : aim.x.getStart() + 0.5f * aim.x.getLength());
    }
    plusHover.setTarget (hover.target == Target::plus ? 1.0f : 0.0f);
    hint.setTarget (none && hasFreeSlot() ? 1.0f : 0.0f);
    moved = plus.tick (dt, 16.0f);
    moved = plusX.tick (dt, follows ? 34.0f : 12.0f) || moved;
    moved = plusHover.tick (dt, 18.0f) || moved;
    return hint.tick (dt, 10.0f) || moved;
}

juce::Range<float> BandDisplay::updateReadouts (double dt)
{
    juce::Range<float> rows;
    struct Place { int band; juce::Rectangle<float> text; float weight; };
    std::vector<Place> places;
    for (int b : order)
    {
        auto& v = bands[(size_t) b];
        const auto before = v.readoutY.current;
        bool moved = false;
        // the number changes 12 times a second at most, so it can be read (the dial's does too)
        v.untilText -= (float) dt;
        const int tenths = juce::roundToInt (v.change.current * 10.0f);
        if (tenths != v.tenths && (v.untilText <= 0.0f || v.text.isEmpty()))
        {
            v.untilText = 1.0f / 12.0f;
            v.tenths = tenths;
            const auto text = v.text = dbText (v.change.current);
            juce::GlyphArrangement glyphs;
            const auto font = st::fonts::semibold (12.4f);
            glyphs.addLineOfText (font, text, 0.0f, 0.0f);
            v.textWidth = st::fonts::stringWidth (font, text);
            v.glyphs.clear();
            glyphs.createPath (v.glyphs);
            v.label.stale = true;
            moved = true;
        }

        // It stands clear of the moving line: pushed along at once, coming back slowly.
        const float x = v.centre(), pillY = getLineY (x), line = at (raster.scene.change, x);
        // above a lift, unless that is where the frequencies are
        const bool up = v.change.current > 0.0f && line > 52.0f;
        const float nearest = up ? juce::jmin (line - 7.5f, pillY - 15.0f) : juce::jmax (v.change.current > 0.0f ? 0.0f : line + 15.2f, pillY + 22.5f);
        v.readoutY.setTarget (nearest);
        if (v.readout.current < 0.01f) v.readoutY.snap (v.readoutY.target);
        moved = v.readoutY.tick (dt, 5.0f) || moved;
        v.readoutY.current = up ? juce::jmin (v.readoutY.current, nearest) : juce::jmax (v.readoutY.current, nearest);
        if ((moved || ! juce::exactlyEqual (v.readoutY.current, before)) && v.readout.current >= 0.01f)
            rows = both (rows, both (labelRows (before), labelRows (v.readoutY.current)));
        places.push_back ({ b, juce::Rectangle<float> (v.textWidth + 6.0f, 13.0f).withCentre ({ x, v.readoutY.target - 4.5f }),
                            v.select.target * 100.0f + v.hover.target * 50.0f + widthOf (b) * 0.01f });
    }

    // where numbers would run into each other, the selected band's and then the wider bands' stay
    std::stable_sort (places.begin(), places.end(), [] (const Place& a, const Place& b) { return a.weight > b.weight; });
    std::vector<juce::Rectangle<float>> taken;
    for (const auto& p : places)
    {
        auto& v = bands[(size_t) p.band];
        bool free = v.s.used && std::abs (v.change.target) > 0.05f;
        for (const auto& r : taken) free = free && ! r.intersects (p.text);
        for (int b : order) if (b != p.band && v.select.target < 0.5f && v.hover.target < 0.5f) free = free && ! getPillBounds (b).intersects (p.text);
        if (free) taken.push_back (p.text);
        v.readout.setTarget (free ? 1.0f : 0.0f);
        if (v.readout.tick (dt, free ? 10.0f : 7.0f)) rows = both (rows, labelRows (v.readoutY.current));
    }
    return rows;
}

bool BandDisplay::updateListen (double dt)
{
    const bool on = selected >= 0 && bands[(size_t) selected].s.used
                 && (bands[(size_t) selected].s.source == (int) Source::custom || bands[(size_t) selected].s.source == (int) Source::sidechainCustom);
    listen.setTarget (on ? 1.0f : 0.0f);
    bool moved = listen.tick (dt, 14.0f);
    if (! on) return moved;
    const auto& s = bands[(size_t) selected].s;
    const bool fresh = listen.current < 0.3f && drag == Drag::none;
    for (auto [a, hz] : { std::pair { &listenLow, s.scLowHz }, { &listenHigh, s.scHighHz } })
    {
        if (fresh) a->snap (xForHz (hz)); else a->setTarget (xForHz (hz));
        moved = a->tick (dt, drag == Drag::listen ? 90.0f : 18.0f) || moved;
    }
    return moved;
}

void BandDisplay::updateMeter (double dt)
{
    const auto reading = proc.outputMeter.read();
    float loudest = -120.0f;
    for (size_t c = 0; c < 2; ++c)
    {
        const float now = still != nullptr ? still->outDb[c] : juce::Decibels::gainToDecibels (reading.peak[c], -120.0f);
        level[c] = still != nullptr ? now : juce::jmax (now, level[c] - 26.0f * (float) dt, -120.0f);
        loudest = juce::jmax (loudest, now);
    }
    if (still != nullptr) outHold = still->outHoldDb;
    else if ((outHoldFor += dt) > 2.0 || loudest >= outHold) { outHold = loudest; outHoldFor = 0.0; }

    // bars in quarter px and the number as it is written: a meter that stands still costs nothing
    auto bar = [] (float db) { return juce::roundToInt (4.0f * (meterBottom - meterTop) * clamp01 (1.0f + db / meterRange)); };
    const std::array<int, 3> now { bar (level[0]), bar (level[1]), outHold > -99.0f ? juce::roundToInt (outHold * 10.0f) : -10000 };
    if (now != meterShown) { meterShown = now; repaint (getMeterBounds().getSmallestIntegerContainer()); }
}

//==============================================================================
float BandDisplay::pillWidth (int b) const
{
    const auto& v = bands[(size_t) b];
    const auto& own = territory[(size_t) b];
    const float c = v.centre();
    const float left = below[(size_t) b] >= 0 ? 9.8f * joint[(size_t) below[(size_t) b]].current : 0.0f, right = 9.8f * joint[(size_t) b].current;
    float room = 2.0f * juce::jmin (c - own.getStart() - left, own.getEnd() - c - right) - 2.0f;
    room = juce::jmin (room, 2.0f * juce::jmin (c, plotWidth - c) + 8.0f);
    const float betweenGrips = getGripBounds (b, true).getX() - getGripBounds (b, false).getRight() - 2.0f;
    return juce::jlimit (9.0f, pillWide, mix (room, juce::jmin (room, betweenGrips), v.select.current));
}

juce::Rectangle<float> BandDisplay::getPillBounds (int b) const
{
    const auto& v = bands[(size_t) b];
    const float width = pillWidth (b);
    const float x = juce::jlimit (0.5f * width + 1.0f, plotWidth - 0.5f * width, v.centre());
    return juce::Rectangle<float> (width, pillHigh).withCentre ({ x, getLineY (x) });
}

juce::Rectangle<float> BandDisplay::getGripBounds (int b, bool high) const
{
    // a narrow band's grips move outwards, so its pill keeps some room
    const auto& v = bands[(size_t) b];
    const float out = 6.5f * clamp01 ((46.0f - widthOf (b)) / 30.0f), edge = high ? v.high.current : v.low.current;
    const float x = juce::jlimit (4.5f, plotWidth - 1.0f, edge + (high ? out : -out));
    return juce::Rectangle<float> (7.2f, pillHigh).withCentre ({ x, getLineY (edge) });
}

juce::Rectangle<float> BandDisplay::getJointBounds (int lower) const
{
    if (! juce::isPositiveAndBelow (lower, kMaxBands) || above[(size_t) lower] < 0) return {};
    const float x = bands[(size_t) lower].high.current;
    return juce::Rectangle<float> (17.6f, 19.2f).withCentre ({ x, getLineY (x) });
}

juce::Rectangle<float> BandDisplay::getPlusBounds() const
{
    if (plus.current < 0.02f) return {};
    return juce::Rectangle<float> (19.2f, 19.2f).withCentre ({ plusX.current, getLineY (plusX.current) });
}

juce::Rectangle<float> BandDisplay::getListenBounds() const
{
    if (listen.current < 0.02f) return {};
    return { listenLow.current, listenY - 6.0f, juce::jmax (1.0f, listenHigh.current - listenLow.current), 12.0f };
}

juce::Rectangle<float> BandDisplay::getMeterBounds() const { return { BandRaster::right, 10.0f, 1040.0f - BandRaster::right, 452.0f }; }

//==============================================================================
void BandDisplay::paintScene (juce::Graphics& g)
{
    if (! ready) settle();
    raster.drawSoft (g, *this);
}

void BandDisplay::paint (juce::Graphics& g)
{
    if (! ready) settle();
    if (g.clipRegionIntersects (getMeterBounds().getSmallestIntegerContainer())) paintMeter (g);
    if (g.getClipBounds().getX() >= (int) BandRaster::right) return;

    raster.draw (g, *this);
    paintFrequencies (g);
    paintListen (g);
    paintPlus (g);
    for (int b : order) paintReadout (g, b);
    for (int b : order) if (b != selected) paintPill (g, b);
    for (int b = 0; b < kMaxBands; ++b) paintJoint (g, b);
    for (int b : order)
    {
        auto& v = bands[(size_t) b];
        const float shown = v.select.current * v.presence.current;
        paintGrip (g, v.gripLow, getGripBounds (b, false), inkOf (b), shown * v.gripLowShown.current);
        paintGrip (g, v.gripHigh, getGripBounds (b, true), inkOf (b), shown * v.gripHighShown.current);
    }
    if (selected >= 0 && bands[(size_t) selected].visible()) paintPill (g, selected);
    paintBubble (g);
}

void BandDisplay::paintFrequencies (juce::Graphics& g)
{
    if (! g.clipRegionIntersects (juce::Rectangle<float> (0.0f, labelBaseline - 12.0f, plotWidth, 16.0f).getSmallestIntegerContainer())) return;
    if (labels.getNumGlyphs() == 0)
    {
        const auto font = st::fonts::medium (11.1f);
        for (const auto& [hz, text] : { std::pair { 50.0f, "50" }, { 100.0f, "100" }, { 200.0f, "200" }, { 500.0f, "500" },
                                        { 1000.0f, "1k" }, { 2000.0f, "2k" }, { 5000.0f, "5k" }, { 10000.0f, "10k" } })
            labels.addLineOfText (font, text, xForHz (hz) - 0.5f * st::fonts::stringWidth (font, text), labelBaseline);
    }
    g.setColour (st::Theme::get().textFaint.withAlpha (0.85f));
    labels.draw (g);
}

/** The number in a dark edge that keeps it readable over lines. As a picture: outlines of text are slow to fill, and this one
    is drawn in every frame while it changes a few times a second. */
void BandDisplay::renderLabel (Shown& v, float scale, juce::Colour ink)
{
    auto& l = v.label;
    if (! l.stale && juce::exactlyEqual (l.scale, scale) && l.ink == ink.getARGB()) return;
    l.stale = false;
    l.scale = scale;
    l.ink = ink.getARGB();

    const int w = (int) std::ceil ((v.textWidth + 2.0f * labelMargin) * scale), h = (int) std::ceil (labelHeight * scale);
    juce::Image letters (juce::Image::SingleChannel, w, h, true, juce::SoftwareImageType());
    {
        juce::Graphics g (letters);
        g.setColour (juce::Colours::white);
        g.fillPath (v.glyphs, juce::AffineTransform::translation (labelMargin, labelRise).scaled (scale));
    }

    // the edge: every point of the letters grown to a soft disc
    const float radius = 1.6f * scale;
    const int reach = (int) std::ceil (radius);
    std::vector<int> grown ((size_t) (w * h), 0);
    const juce::Image::BitmapData src (letters, juce::Image::BitmapData::readOnly);
    for (int dy = -reach; dy <= reach; ++dy)
        for (int dx = -reach; dx <= reach; ++dx)
        {
            const int part = juce::roundToInt (256.0f * clamp01 (radius + 0.5f - std::hypot ((float) dx, (float) dy)));
            if (part == 0) continue;
            for (int y = juce::jmax (0, -dy); y < juce::jmin (h, h - dy); ++y)
            {
                const auto* from = src.getLinePointer (y);
                auto* to = grown.data() + (y + dy) * w;
                for (int x = juce::jmax (0, -dx); x < juce::jmin (w, w - dx); ++x)
                    to[x + dx] = juce::jmax (to[x + dx], (int) from[x * src.pixelStride] * part);
            }
        }

    if (l.image.getWidth() != w || l.image.getHeight() != h) l.image = juce::Image (juce::Image::ARGB, w, h, false);
    juce::Image::BitmapData dst (l.image, juce::Image::BitmapData::writeOnly);
    const auto dark = st::Theme::get().bg1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            auto p = dark.withAlpha ((float) grown[(size_t) (y * w + x)] / (256.0f * 255.0f)).getPixelARGB();
            p.blend (ink.withMultipliedAlpha ((float) *src.getPixelPointer (x, y) / 255.0f).getPixelARGB());
            *reinterpret_cast<juce::PixelARGB*> (dst.getPixelPointer (x, y)) = p;
        }
}

void BandDisplay::paintReadout (juce::Graphics& g, int b)
{
    auto& v = bands[(size_t) b];
    const float a = v.readout.current * v.presence.current;
    if (a < 0.01f || v.text.isEmpty()) return;
    const auto rows = labelRows (v.readoutY.current);
    if (! g.clipRegionIntersects (juce::Rectangle<float> (0.0f, rows.getStart(), BandRaster::right, rows.getLength()).getSmallestIntegerContainer())) return;
    const float scale = raster.getScale();
    renderLabel (v, scale, st::Theme::get().silkInkQuiet.interpolatedWith (inkOf (b), v.select.current));

    const float half = 0.5f * v.textWidth, x = juce::jlimit (half + 4.0f, plotWidth + 6.0f - half, v.centre());
    drawOnPixels (g, v.label.image, { x - half - labelMargin, v.readoutY.current - labelRise }, a);
}

void BandDisplay::paintSprite (juce::Graphics& g, Sprite& s, const Sprite::Key& key, juce::Rectangle<float> r, float alpha,
                               const std::function<void (juce::Graphics&, juce::Rectangle<float>)>& paintIt)
{
    if (alpha < 0.01f || r.isEmpty() || ! g.clipRegionIntersects (r.expanded (spriteMargin + 1.0f).getSmallestIntegerContainer())) return;
    const float scale = raster.getScale();
    const int w = (int) std::ceil ((r.getWidth() + 2.0f * spriteMargin) * scale), h = (int) std::ceil ((r.getHeight() + 2.0f * spriteMargin) * scale);
    if (s.image.getWidth() != w || s.image.getHeight() != h || s.key != key || ! juce::exactlyEqual (s.scale, scale))
    {
        s.key = key;
        s.scale = scale;
        if (s.image.getWidth() != w || s.image.getHeight() != h) s.image = juce::Image (juce::Image::ARGB, w, h, true);
        else s.image.clear (s.image.getBounds());
        juce::Graphics sg (s.image);
        sg.addTransform (juce::AffineTransform::scale (scale));
        paintIt (sg, r.withPosition (spriteMargin, spriteMargin));
    }
    drawOnPixels (g, s.image, r.getPosition().translated (-spriteMargin, -spriteMargin), alpha);
}

/** At the nearest whole device pixel, so the picture stays sharp. */
void BandDisplay::drawOnPixels (juce::Graphics& g, const juce::Image& image, juce::Point<float> at, float alpha) const
{
    const float scale = raster.getScale();
    const auto phase = raster.getPhase(), p = at * scale + phase;
    juce::Graphics::ScopedSaveState state (g);
    g.setOpacity (alpha);
    g.drawImageTransformed (image, juce::AffineTransform::translation (std::round (p.x) - phase.x, std::round (p.y) - phase.y).scaled (1.0f / scale));
}

void BandDisplay::paintPill (juce::Graphics& g, int b)
{
    auto& v = bands[(size_t) b];
    const bool dragged = pressed.band == b && pressed.target == Target::pill && drag != Drag::none;
    const float sel = v.select.current, hov = juce::jmax (v.hover.current, dragged ? 1.0f : 0.0f);
    const auto bounds = getPillBounds (b);
    const auto colour = inkOf (b);
    const char* letter = bounds.getWidth() <= 12.0f ? nullptr : v.s.mute ? "M" : v.s.solo ? "S" : nullptr;
    const Sprite::Key key { colour.getARGB(), steps (sel), steps (hov), steps (v.off.current), letter != nullptr ? (juce::uint32) letter[0] : 0u, steps (bounds.getWidth()) };
    paintSprite (g, v.pill, key, bounds, v.presence.current, [&] (juce::Graphics& sg, juce::Rectangle<float> pill)
    {
        const auto& t = st::Theme::get();
        const float r = 0.5f * juce::jmin (pill.getHeight(), pill.getWidth());
        st::paint::softShadow (sg, pill.translated (0.0f, 1.8f), r, 5.0f, 0.5f);
        sg.setColour (t.bg1.interpolatedWith (t.bg2, 0.6f));
        sg.fillRoundedRectangle (pill, r);
        sg.setColour (colour.withMultipliedAlpha (0.28f * sel + 0.10f * hov));
        sg.fillRoundedRectangle (pill, r);
        sg.setColour (colour.withMultipliedAlpha (mix (0.75f, 1.0f, juce::jmax (sel, 0.7f * hov))));
        sg.drawRoundedRectangle (pill, r, mix (1.04f, 1.52f, sel));

        sg.setColour (colour.interpolatedWith (t.curve, sel * (1.0f - 0.5f * v.off.current)));
        if (letter != nullptr) style::textOn (sg, letter, st::fonts::bold (11.2f), pill.getCentreX(), pill.getCentreY() + 4.0f);
        else sg.fillRoundedRectangle (juce::Rectangle<float> (pill.getWidth() * 0.36f + 1.6f, 1.6f).withCentre (pill.getCentre()), 0.8f);
    });
}

void BandDisplay::paintGrip (juce::Graphics& g, Sprite& s, juce::Rectangle<float> bounds, juce::Colour colour, float a)
{
    paintSprite (g, s, { colour.getARGB() }, bounds, a, [colour] (juce::Graphics& sg, juce::Rectangle<float> r)
    {
        const auto& t = st::Theme::get();
        st::paint::softShadow (sg, r.translated (0.0f, 1.8f), 3.6f, 5.0f, 0.5f);
        sg.setColour (t.bg1.interpolatedWith (t.bg2, 0.6f));
        sg.fillRoundedRectangle (r, 3.6f);
        sg.setColour (colour);
        sg.drawRoundedRectangle (r, 3.6f, 1.12f);
        sg.setColour (t.curve);
        sg.fillRoundedRectangle (juce::Rectangle<float> (1.28f, 0.364f * r.getHeight() + 1.28f).withCentre (r.getCentre()), 0.64f);
    });
}

void BandDisplay::paintJoint (juce::Graphics& g, int lower)
{
    auto& v = bands[(size_t) lower];
    const float lit = v.jointLit.current;
    paintSprite (g, v.button, { steps (lit) }, getJointBounds (lower), joint[(size_t) lower].current, [lit] (juce::Graphics& sg, juce::Rectangle<float> r)
    {
        const auto& t = st::Theme::get();
        st::paint::softShadow (sg, r.translated (0.0f, 1.8f), 5.6f, 5.0f, 0.5f);
        sg.setColour (t.bg1.interpolatedWith (t.bg2, 0.6f).interpolatedWith (t.bg3, 0.7f * lit));
        sg.fillRoundedRectangle (r, 5.6f);
        sg.setColour (juce::Colours::white.withAlpha (0.2f + 0.14f * lit));
        sg.drawRoundedRectangle (r, 5.6f, 0.8f);

        const auto c = r.getCentre();
        juce::Path p;
        for (const float side : { 1.0f, -1.0f })
        {
            p.startNewSubPath (c.x - 4.0f * side, c.y - 4.0f);
            p.cubicTo (c.x - 0.8f * side, c.y - 4.0f, c.x - 1.6f * side, c.y + 4.0f, c.x + 4.0f * side, c.y + 4.0f);
        }
        sg.setColour (t.silkInkQuiet.interpolatedWith (t.text, 0.15f + 0.85f * lit));
        sg.strokePath (p, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    });
}

void BandDisplay::paintPlus (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    if (const auto r = getPlusBounds(); ! r.isEmpty() && g.clipRegionIntersects (r.expanded (1.0f).getSmallestIntegerContainer()))
    {
        const float a = plus.current, lit = plusHover.current;
        const auto c = r.getCentre();
        g.setColour (t.bg1.interpolatedWith (t.bg2, 0.75f).interpolatedWith (t.bg3, 0.8f * lit).withMultipliedAlpha (a));
        g.fillEllipse (r);

        // a whole number of dashes, so the ring closes evenly
        constexpr int dashes = 13;
        juce::Path ring;
        for (int i = 0; i < dashes; ++i)
        {
            const float from = juce::MathConstants<float>::twoPi * (float) i / (float) dashes;
            ring.addCentredArc (c.x, c.y, 9.6f, 9.6f, 0.0f, from, from + juce::MathConstants<float>::pi / (float) dashes, true);
        }
        g.setColour (juce::Colours::white.withAlpha ((0.2f + 0.25f * lit) * a));
        g.strokePath (ring, juce::PathStrokeType (0.8f));
        g.setColour (t.silkInkQuiet.interpolatedWith (t.curve, lit).withMultipliedAlpha (a));
        g.fillRoundedRectangle (juce::Rectangle<float> (7.15f, 1.2f).withCentre (c), 0.6f);
        g.fillRoundedRectangle (juce::Rectangle<float> (1.2f, 7.15f).withCentre (c), 0.6f);
    }
    if (hint.current > 0.01f && g.clipRegionIntersects (juce::Rectangle<float> (0.0f, zeroY + 18.0f, plotWidth, 20.0f).getSmallestIntegerContainer()))
    {
        g.setColour (t.textFaint.withMultipliedAlpha (hint.current));
        style::textOn (g, "Click + to add a band", st::fonts::medium (12.4f), 0.5f * plotWidth, zeroY + 33.0f);
    }
}

/** The range a band listens to when it is not its own: a thin bar with a grip at each end, under the frequencies. */
void BandDisplay::paintListen (juce::Graphics& g)
{
    const auto r = getListenBounds();
    if (r.isEmpty() || selected < 0 || ! g.clipRegionIntersects (r.expanded (4.0f).getSmallestIntegerContainer())) return;
    const auto& t = st::Theme::get();
    const float a = listen.current, lit = hover.target == Target::listenBar || hover.target == Target::listenLow || hover.target == Target::listenHigh ? 1.0f : 0.0f;
    const auto colour = inkOf (selected);
    g.setColour (juce::Colours::black.withAlpha (0.35f * a));
    g.fillRoundedRectangle (r.withSizeKeepingCentre (r.getWidth() + 2.0f, 4.4f), 2.2f);
    g.setColour (colour.withMultipliedAlpha ((0.55f + 0.2f * lit) * a));
    g.fillRoundedRectangle (r.withSizeKeepingCentre (r.getWidth(), 2.4f), 1.2f);
    for (const float x : { r.getX(), r.getRight() })
    {
        const auto grip = juce::Rectangle<float> (5.0f, 11.0f).withCentre ({ juce::jlimit (3.5f, plotWidth - 1.0f, x), listenY });
        g.setColour (t.bg1.interpolatedWith (t.bg2, 0.6f).withMultipliedAlpha (a));
        g.fillRoundedRectangle (grip, 2.5f);
        g.setColour (colour.withMultipliedAlpha (a));
        g.drawRoundedRectangle (grip, 2.5f, 1.0f);
    }
}

void BandDisplay::paintMeter (juce::Graphics& g)
{
    // only the bars move all the time
    const auto& t = st::Theme::get();
    meterStill.draw (g, *this, getMeterBounds().getSmallestIntegerContainer(), meterShown[2], [&] (juce::Graphics& p)
    {
        p.setColour (juce::Colours::black.withAlpha (0.4f));
        for (const float x : meterX) p.fillRoundedRectangle (x, meterTop, meterWidth, meterBottom - meterTop, 2.4f);
        p.setColour (meterShown[2] > 0 ? t.danger : t.silkInk);
        style::textOn (p, meterShown[2] > -10000 ? juce::String ((float) meterShown[2] * 0.1f, 1) : juce::String ("-inf"), st::fonts::semibold (11.1f), meterCentre, 24.2f);
        p.setColour (t.textFaint);
        style::textOn (p, "Out", st::fonts::semibold (11.6f), meterCentre, 453.0f);
    });
    g.setGradientFill ({ t.silkMark.interpolatedWith (t.spectrum, 0.45f).withAlpha (0.9f), 0.0f, meterTop - 3.0f, t.textFaint.withAlpha (0.45f), 0.0f, meterBottom, false });
    for (size_t c = 0; c < 2; ++c)
        if (const float high = 0.25f * (float) meterShown[c]; high >= 0.5f)
            g.fillRoundedRectangle (meterX[c], meterBottom - high, meterWidth, high, juce::jmin (2.4f, 0.5f * high));
}

void BandDisplay::showBubble (const juce::String& text, juce::Point<float> where)
{
    bubble.setTarget (1.0f);
    bubblePill = -1;
    bubbleOnLine = false;
    if (text == bubbleText && where == bubbleAt) return;
    bubbleText = text;
    bubbleAt = where;
    repaint (0, 0, juce::roundToInt (BandRaster::right), 420);
}

void BandDisplay::showBubbleAtPill (const juce::String& text, int band)
{
    showBubble (text, bubbleAt);
    bubblePill = band;
    placeBubble();
}

void BandDisplay::showBubbleOnLine (const juce::String& text, float x)
{
    showBubble (text, { x, bubbleAt.y });
    bubbleOnLine = true;
    placeBubble();
}

/** Above a pill, or below it where there is no room. */
juce::Point<float> BandDisplay::besidePill (int band) const
{
    const auto pill = getPillBounds (band);
    return { pill.getCentreX(), pill.getY() > 66.0f ? pill.getY() - 18.0f : pill.getBottom() + 18.0f };
}

/** Keeps it with the pill or the line, which glide on after the last movement of the mouse. */
bool BandDisplay::placeBubble()
{
    const auto before = bubbleAt;
    if (bubblePill >= 0 && bands[(size_t) bubblePill].visible()) bubbleAt = besidePill (bubblePill);
    else if (bubbleOnLine) bubbleAt.y = aboveLine (bubbleAt.x);
    return bubble.current > 0.01f && bubbleAt != before;
}

void BandDisplay::paintBubble (juce::Graphics& g)
{
    const float a = bubble.current;
    if (a < 0.01f || bubbleText.isEmpty()) return;
    const auto& t = st::Theme::get();
    const auto font = st::fonts::semibold (11.6f);
    const float w = st::fonts::stringWidth (font, bubbleText) + 16.0f;
    const auto r = juce::Rectangle<float> (w, 20.0f).withCentre ({ juce::jlimit (0.5f * w + 4.0f, plotWidth - 0.5f * w, bubbleAt.x), bubbleAt.y });
    g.setColour (t.bg1.withAlpha (0.94f * a));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (juce::Colours::white.withAlpha (0.13f * a));
    g.drawRoundedRectangle (r.reduced (0.4f), 6.0f, 0.8f);
    g.setColour (t.text.withAlpha (a));
    style::textOn (g, bubbleText, font, r.getCentreX(), r.getCentreY() + 4.1f);
}

//==============================================================================
BandDisplay::Hit BandDisplay::hitAt (juce::Point<float> p) const
{
    if (getMeterBounds().contains (p)) return { Target::meter };
    if (p.x < 0.0f || p.x > plotWidth + 4.0f || p.y < 0.0f || p.y > (float) getHeight()) return {};

    if (const auto r = getListenBounds(); ! r.isEmpty() && selected >= 0 && r.expanded (6.0f, 2.0f).contains (p))
    {
        const float toLow = std::abs (p.x - r.getX()), toHigh = std::abs (p.x - r.getRight());
        if (juce::jmin (toLow, toHigh) < 6.5f) return { toLow < toHigh ? Target::listenLow : Target::listenHigh, selected };
        return { Target::listenBar, selected };
    }

    auto usable = [this] (int b) { return bands[(size_t) b].s.used && bands[(size_t) b].visible(); };
    if (selected >= 0 && usable (selected))
        for (const bool high : { false, true })
        {
            const int partner = high ? above[(size_t) selected] : below[(size_t) selected];
            if (partner >= 0) continue;
            auto r = getGripBounds (selected, high).expanded (1.0f, 4.0f);
            r = high ? r.withRight (r.getRight() + 4.0f) : r.withLeft (r.getX() - 4.0f);
            if (r.contains (p)) return { high ? Target::edgeHigh : Target::edgeLow, selected };
        }
    for (int b : order)
        if (joint[(size_t) b].current > 0.5f && getJointBounds (b).expanded (1.0f, 2.0f).contains (p)) return { Target::joint, b };

    if (selected >= 0 && usable (selected) && getPillBounds (selected).expanded (1.0f, 3.0f).contains (p)) return { Target::pill, selected };
    for (int b : order)
        if (usable (b) && getPillBounds (b).expanded (1.0f, 3.0f).contains (p)) return { Target::pill, b };
    if (plus.current > 0.3f && getPlusBounds().expanded (2.0f).contains (p)) return { Target::plus };

    // edge lines: the nearest within reach; a shared edge counts as the lower band's
    Hit best;
    float nearest = 4.5f;
    if (p.y > edgeTop && p.y < edgeBottom)
        for (int b : order)
        {
            if (! usable (b)) continue;
            for (const bool high : { false, true })
            {
                const float d = std::abs (p.x - (high ? bands[(size_t) b].high.current : bands[(size_t) b].low.current));
                if (d >= nearest) continue;
                nearest = d;
                const int lower = high ? -1 : below[(size_t) b];
                best = lower >= 0 ? Hit { Target::edgeHigh, lower } : Hit { high ? Target::edgeHigh : Target::edgeLow, b };
            }
        }
    if (best.target != Target::none) return best;

    if (selected >= 0 && usable (selected) && p.x >= bands[(size_t) selected].low.current && p.x <= bands[(size_t) selected].high.current) return { Target::body, selected };
    for (int b : order)
        if (usable (b) && p.x >= bands[(size_t) b].low.current && p.x <= bands[(size_t) b].high.current) return { Target::body, b };
    return { Target::empty };
}

void BandDisplay::setHover (Hit h)
{
    if (h == hover) return;
    hover = h;
    using C = juce::MouseCursor;
    switch (h.target)
    {
        case Target::pill:       setMouseCursor (C::UpDownLeftRightResizeCursor); break;
        case Target::edgeLow:
        case Target::edgeHigh:
        case Target::joint:
        case Target::listenLow:
        case Target::listenHigh: setMouseCursor (C::LeftRightResizeCursor); break;
        case Target::listenBar:  setMouseCursor (C::DraggingHandCursor); break;
        case Target::plus:
        case Target::meter:      setMouseCursor (C::PointingHandCursor); break;
        case Target::none:
        case Target::body:
        case Target::empty:      setMouseCursor (C::NormalCursor); break;
    }

    // an edge tells its frequency
    if (drag != Drag::none) return;
    const bool edge = h.target == Target::edgeLow || h.target == Target::edgeHigh;
    if (edge)
    {
        const auto& v = bands[(size_t) h.band];
        const float x = h.target == Target::edgeHigh ? v.high.current : v.low.current;
        showBubbleOnLine (st::params::formatHz (h.target == Target::edgeHigh ? juce::jmin (v.s.highHz, limits::freqMax) : v.s.lowHz), x);
    }
    else bubble.setTarget (0.0f);
    repaint (0, 0, juce::roundToInt (BandRaster::right), juce::roundToInt (BandRaster::bottom));
}

juce::String BandDisplay::getTooltip()
{
    const juce::String cmd (st::platform::kCmdKey), alt (st::platform::kAltKey), resets = cmd + "- or " + alt + "-click ";
    const auto edge = [&] (const juce::String& drag, bool shared) { return drag + " Double-click to type its frequency; " + resets + (shared ? "puts it in the middle of both." : "makes the band two octaves wide."); };
    switch (hover.target)
    {
        case Target::pill:       return juce::String (bands[(size_t) hover.band].s.solo ? "Solo. " : bands[(size_t) hover.band].s.mute ? "Muted. " : bands[(size_t) hover.band].s.bypass ? "Off. " : "")
                                      + "Drag up or down for gain, sideways to move the band, with " + alt + " for the threshold. Double-click to type the gain; " + resets + "resets it. Scroll for range, with "
                                      + cmd + " for gain.";
        case Target::edgeLow:    return edge ("Drag to set where the band begins.", false);
        case Target::edgeHigh:   return above[(size_t) hover.band] >= 0 ? edge ("Drag to move the edge of both bands.", true) : edge ("Drag to set where the band ends.", false);
        case Target::joint:      return "These bands are joined. Drag to move their edge, click to pull them apart; " + resets + "puts it in the middle of both.";
        case Target::plus:       return "Add a band here";
        case Target::listenLow:
        case Target::listenHigh: return "An end of the range this band listens to. Drag it, or double-click to type its frequency; " + resets + "puts it where the band itself ends.";
        case Target::listenBar:  return "The range this band listens to. Drag it or its ends; double-click to go back to the band's own range.";
        case Target::meter:      return "Output level. Click to reset the held value.";
        case Target::none: case Target::empty: case Target::body: break;
    }
    return {};
}

//==============================================================================
void BandDisplay::selectFromHere (int b)
{
    if (selected == b) return;
    setSelectedBand (b);
    if (onSelectionChanged) onSelectionChanged (b);
}

int BandDisplay::addAt (float hz)
{
    const int b = actions.addBand (hz);
    if (b >= 0) selectFromHere (b);
    return b;
}

/** Opens a host gesture on these parameters; the first call of a drag also starts the undo step. */
void BandDisplay::touch (const juce::String& stepName, int band, std::initializer_list<const char*> suffixes)
{
    if (touched.empty()) actions.beginStep (stepName);
    for (auto* s : suffixes)
    {
        auto& p = proc.param (ids::band (band, s));
        if (std::find (touched.begin(), touched.end(), &p) != touched.end()) continue;
        p.beginChangeGesture();
        touched.push_back (&p);
    }
}

void BandDisplay::set (int band, const char* suffix, float plainValue)
{
    auto& p = proc.param (ids::band (band, suffix));
    const float v = p.convertTo0to1 (plainValue);
    if (! juce::exactlyEqual (v, p.getValue())) p.setValueNotifyingHost (v);
}

void BandDisplay::letGo()
{
    for (auto* p : touched) p->endChangeGesture();
    if (! touched.empty()) actions.endStep();
    touched.clear();
    drag = Drag::none;
    gainMoves = placeMoves = false;
    edge = {};
}

juce::RangedAudioParameter* BandDisplay::valueOf (const Hit& h) const
{
    if (h.band < 0) return nullptr;
    switch (h.target)
    {
        case Target::pill:       return &proc.param (ids::band (h.band, "gain"));
        case Target::edgeLow:    return &proc.param (ids::band (h.band, "low"));
        case Target::edgeHigh:
        case Target::joint:      return &proc.param (ids::band (h.band, "high"));
        case Target::listenLow:  return &proc.param (ids::band (h.band, "sc_low"));
        case Target::listenHigh: return &proc.param (ids::band (h.band, "sc_high"));
        case Target::none: case Target::empty: case Target::body: case Target::plus: case Target::listenBar: case Target::meter: break;
    }
    return nullptr;
}

/** As one undo step, and no further than a drag goes. */
void BandDisplay::setValueOf (const Hit& h, float v)
{
    if (! proc.isBandUsed (h.band)) return;             // (it can go while its value is typed)
    if (h.target == Target::pill) actions.setValue (h.band, "gain", v, "Band gain");
    else if (isEdge (h)) actions.moveEdge (edgeAt (h), v);
    else actions.setListeningEnd (h.band, h.target == Target::listenHigh, v);
    bubble.setTarget (0.0f);                            // it told the value from before
    hover = { Target::none, -2 };
}

void BandDisplay::resetValueOf (const Hit& h)
{
    const auto s = proc.getBandSettings (h.band);
    if (h.target == Target::listenBar) actions.listenToOwnRange (h.band);
    else setValueOf (h, h.target == Target::pill ? 0.0f : isEdge (h) ? actions.getUsualPlace (edgeAt (h)) : h.target == Target::listenHigh ? s.highHz : s.lowHz);
    clickSpent = true;                                  // the handle has gone from there: a quick second click is not for what is there now
}

void BandDisplay::typeValueOf (const Hit& h)
{
    const float x = h.target == Target::edgeLow ? bands[(size_t) h.band].low.current : bands[(size_t) h.band].high.current;
    const auto at = h.target == Target::pill ? besidePill (h.band) : isEdge (h) ? juce::Point<float> (x, aboveLine (x))
                                             : juce::Point<float> (h.target == Target::listenLow ? listenLow.current : listenHigh.current, listenY + 21.0f);
    const auto area = juce::Rectangle<float> (66.0f, 20.0f).withCentre ({ juce::jlimit (37.0f, plotWidth - 33.0f, at.x), at.y });
    auto& p = *valueOf (h);
    valueEntry.open (*this, area.toNearestInt(), p.getText (p.getValue(), 32), [this, h, &p] (const juce::String& typed)
    {
        if (const auto v = st::params::readValue (p, typed)) setValueOf (h, p.convertFrom0to1 (*v));
    });
}

void BandDisplay::mouseMove (const juce::MouseEvent& e)
{
    if (wheel.isResting (e)) return;                    // what the wheel turns moves away from under it
    pointer = e.position;
    setHover (hitAt (e.position));
}

void BandDisplay::mouseExit (const juce::MouseEvent&)
{
    pointer = { -1000.0f, -1000.0f };
    if (drag == Drag::none) setHover ({});
}

void BandDisplay::mouseDown (const juce::MouseEvent& e)
{
    letGo();
    st::ValueEntry::closeAny();                         // what was typed moves handles and limits: before they are looked at
    pointer = e.position;
    if (e.getNumberOfClicks() > 1 && clickSpent) { pressed = {}; return; }
    clickSpent = false;
    setHover (hitAt (e.position));
    pressed = hover;
    pressedAt = e.position;
    trail.begin (e);
    travelled = raw = origin = {};
    const int b = pressed.band;

    if (e.mods.isPopupMenu())
    {
        const float hz = hzForX (e.position.x);
        const auto h = std::exchange (pressed, {});
        if (b < 0) return;
        selectFromHere (b);
        if (auto* p = valueOf (h)) st::showParameterMenu (*this, *p, [this, h] { resetValueOf (h); }, [&] (juce::PopupMenu& m) { addBandItems (m, b, hz); m.addSeparator(); });
        else st::showMenu (createBandMenu (b, hz), this, {}, true);
        return;
    }

    const bool quickReset = e.mods.isCommandDown() || e.mods.isAltDown();
    switch (pressed.target)
    {
        case Target::meter:
            outHold = -120.0f;
            break;
        case Target::empty:
            selectFromHere (-1);
            break;
        case Target::body:
            selectFromHere (b);
            break;
        case Target::plus:
            addAt (hzForX (plusX.current));
            clickSpent = true;
            break;
        case Target::pill:
            selectFromHere (b);
            if (e.mods.isCommandDown())
            {
                resetValueOf (pressed);
                pressed = {};
                break;
            }
            drag = e.mods.isAltDown() ? Drag::threshold : Drag::pending;
            startValue = proc.getBandSettings (b).gainDb;
            if (drag == Drag::threshold)
            {
                auto& p = proc.param (ids::band (b, "threshold"));
                thresholdDrag.begin (*this, e, p.getValue(), st::feel::pixelsFor (p));
            }
            break;
        case Target::joint:
        case Target::edgeLow:
        case Target::edgeHigh:
            if (const auto here = edgeAt (pressed); here.lower < 0 || here.upper < 0) selectFromHere (b);
            if (quickReset) { resetValueOf (pressed); pressed = {}; break; }
            edge = edgeAt (pressed);
            startLow = xForHz (edge.upper >= 0 ? proc.getBandSettings (edge.upper).lowHz : proc.getBandSettings (edge.lower).highHz);
            drag = Drag::edge;
            break;
        case Target::listenLow:
        case Target::listenHigh:
        case Target::listenBar:
            if (quickReset) { resetValueOf (pressed); pressed = {}; break; }
            startLow = xForHz (proc.getBandSettings (b).scLowHz);
            startHigh = xForHz (proc.getBandSettings (b).scHighHz);
            drag = Drag::listen;
            break;
        case Target::none:
            break;
    }
}

void BandDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (drag == Drag::none) return;
    pointer = e.position;
    raw = e.position - pressedAt;
    travelled = trail.move (e);

    if (drag == Drag::pending || drag == Drag::pill) dragPill (e);
    else if (drag == Drag::edge) dragEdge (e);
    else if (drag == Drag::listen) dragListen (e);
    else if (const float at = thresholdDrag.move (e); std::abs (raw.y) > 2.0f || ! touched.empty())
    {
        const int b = pressed.band;
        touch ("Band threshold", b, { "threshold" });
        set (b, "threshold", proc.param (ids::band (b, "threshold")).convertFrom0to1 (at));
        showBubbleAtPill ("Threshold " + dbText (proc.getBandSettings (b).thresholdDb, false), b);
    }
}

void BandDisplay::dragPill (const juce::MouseEvent&)
{
    const int b = pressed.band;
    // One way at a time at first, so a gain change does not move the band a little and the other way round; a clear move the
    // other way takes that up too. What it took to get there is not jumped over.
    if (! gainMoves && std::abs (raw.y) > (placeMoves ? 14.0f : 3.0f) && (placeMoves || std::abs (raw.y) >= std::abs (raw.x)))
    {
        const float slack = placeMoves ? 14.0f : 3.0f;
        gainMoves = true;
        origin.y = juce::jlimit (-slack, slack, travelled.y);
        touch ("Band gain", b, { "gain" });
    }
    if (! placeMoves && std::abs (raw.x) > (gainMoves ? 14.0f : 3.0f) && (gainMoves || std::abs (raw.x) > std::abs (raw.y)))
    {
        const float slack = gainMoves ? 14.0f : 3.0f;
        placeMoves = true;
        origin.x = juce::jlimit (-slack, slack, travelled.x);
        const auto s = proc.getBandSettings (b);
        const int under = actions.neighbourBelow (b), over = actions.neighbourAbove (b);
        startLow = xForHz (s.lowHz);
        startHigh = xForHz (s.highHz);
        limitLow = juce::jmin (s.lowHz, under >= 0 ? proc.getBandSettings (under).highHz : limits::freqMin);
        limitHigh = juce::jmax (juce::jmin (limits::freqMax, s.highHz), over >= 0 ? proc.getBandSettings (over).lowHz : limits::freqMax);
        touch ("Move band", b, { "low", "high" });
    }
    if (! gainMoves && ! placeMoves) return;
    drag = Drag::pill;

    if (gainMoves) set (b, "gain", juce::jlimit (-limits::gainMax, limits::gainMax, dbForY (yForDb (startValue) + travelled.y - origin.y)));
    if (placeMoves)
    {
        const float width = startHigh - startLow, from = xForHz (limitLow), to = xForHz (limitHigh) - width, x = startLow + travelled.x - origin.x;
        float low = 0.0f, high = 0.0f;
        if (x - from < snapPx || to <= from) { low = limitLow; high = to <= from ? limitHigh : hzForX (from + width); }
        else if (to - x < snapPx)            { low = hzForX (to); high = limitHigh; }
        else                                 { low = hzForX (x); high = hzForX (x + width); }
        const bool up = low > proc.getBandSettings (b).lowHz;
        set (b, up ? "high" : "low", up ? high : low);      // the leading edge first: the band never turns inside out
        set (b, up ? "low" : "high", up ? low : high);
    }

    const auto s = proc.getBandSettings (b);
    const bool sideways = placeMoves && (! gainMoves || std::abs (travelled.x - origin.x) > std::abs (travelled.y - origin.y));
    showBubbleAtPill (sideways ? st::params::formatHz (s.lowHz) + dash + st::params::formatHz (juce::jmin (s.highHz, limits::freqMax)) : dbText (s.gainDb), b);
}

void BandDisplay::dragEdge (const juce::MouseEvent&)
{
    if (touched.empty())
    {
        if (std::abs (raw.x) <= 2.0f) return;
        if (edge.lower >= 0) touch ("Move band edge", edge.lower, { "high" });
        if (edge.upper >= 0) touch ("Move band edge", edge.upper, { "low" });
    }
    const float x = startLow + travelled.x - origin.x, from = xForHz (edge.from), to = xForHz (edge.to);
    float hz = hzForX (x);
    if (x - from < (edge.lower < 0 ? snapPx : 0.0f)) hz = edge.from;            // the neighbour's edge: it snaps to it
    else if (to - x < (edge.upper < 0 ? snapPx : 0.0f)) hz = edge.to;
    if (edge.lower >= 0) set (edge.lower, "high", hz);
    if (edge.upper >= 0) set (edge.upper, "low", hz);
    showBubbleOnLine (st::params::formatHz (hz), xForHz (hz));
}

void BandDisplay::dragListen (const juce::MouseEvent&)
{
    const int b = pressed.band;
    if (touched.empty())
    {
        if (std::abs (raw.x) <= 2.0f) return;
        if (pressed.target != Target::listenHigh) touch ("Listening range", b, { "sc_low" });
        if (pressed.target != Target::listenLow) touch ("Listening range", b, { "sc_high" });
    }
    const float dx = travelled.x - origin.x, least = octavePx * std::log2 (limits::minWidth), width = startHigh - startLow;
    auto s = proc.getBandSettings (b);
    auto end = [] (float x) { return x < 3.0f ? 0.0f : (x > plotWidth - 3.0f ? plotWidth : x); };
    if (pressed.target == Target::listenLow)       set (b, "sc_low", hzForX (end (juce::jlimit (0.0f, startHigh - least, startLow + dx))));
    else if (pressed.target == Target::listenHigh) set (b, "sc_high", hzForX (end (juce::jlimit (startLow + least, plotWidth, startHigh + dx))));
    else
    {
        const float x = juce::jlimit (0.0f, juce::jmax (0.0f, plotWidth - width), startLow + dx);
        set (b, "sc_low", hzForX (x));
        set (b, "sc_high", hzForX (x + width));
    }
    s = proc.getBandSettings (b);
    const float high = juce::jmin (s.scHighHz, limits::freqMax);
    const float x = pressed.target == Target::listenLow ? xForHz (s.scLowHz) : pressed.target == Target::listenHigh ? xForHz (high) : 0.5f * (xForHz (s.scLowHz) + xForHz (high));
    showBubble (pressed.target == Target::listenLow ? st::params::formatHz (s.scLowHz) : pressed.target == Target::listenHigh ? st::params::formatHz (high)
                    : st::params::formatHz (s.scLowHz) + dash + st::params::formatHz (high), { x, listenY + 21.0f });
}

void BandDisplay::mouseUp (const juce::MouseEvent& e)
{
    const bool clicked = drag == Drag::edge && touched.empty() && pressed.target == Target::joint;
    const bool altClicked = drag == Drag::threshold && touched.empty() && raw.getDistanceFromOrigin() < 3.0f;
    const int lower = pressed.band;
    letGo();
    if (altClicked) resetValueOf (pressed);
    pressed = {};
    if (clicked)
    {
        actions.separate (lower);
        clickSpent = true;
    }
    bubble.setTarget (0.0f);
    if (thresholdDrag.isActive()) { pointer = pressedAt; thresholdDrag.end (e); } else pointer = e.position;
    hover = { Target::none, -2 };       // look afresh: things have moved under the pointer
    setHover (getLocalBounds().toFloat().contains (pointer) ? hitAt (pointer) : Hit {});
}

void BandDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (clickSpent || e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu()) return;
    const auto h = hitAt (e.position);
    if (valueOf (h) != nullptr) typeValueOf (h);
    else if (h.target == Target::listenBar) resetValueOf (h);
    else if (h.target == Target::empty) { addAt (hzForX (e.position.x)); clickSpent = true; }
}

void BandDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! wheel.goesOn (e) || wheelOn.band < 0)
    {
        wheelOn = hitAt (e.position);
        if (isEdge (wheelOn))
        {
            if (! juce::exactlyEqual (st::feel::wheelSteps (e, w), 0.0f)) st::ValueEntry::closeAny();      // (what was typed may be its limit)
            wheelEdge = edgeAt (wheelOn);
        }
    }
    if (wheelOn.band >= 0 && drag == Drag::none && proc.isBandUsed (wheelOn.band)) turnWheelOn (wheelOn, e, w);
}

void BandDisplay::turnWheelOn (const Hit& h, const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int b = h.band;
    auto* um = &proc.undoManager;
    const float steps = st::feel::wheelSteps (e, w);
    if (isEdge (h))
    {
        // (as it was when the turn began: one that comes to touch its neighbour doesn't take that along)
        auto& p = *valueOf (h);
        if (! wheel.turnBy (p, um, steps, juce::Range<float> (wheelEdge.from, wheelEdge.to))) return;
        if (wheelEdge.lower >= 0 && wheelEdge.upper >= 0 && proc.isBandUsed (wheelEdge.upper))
        {
            auto& other = proc.param (ids::band (wheelEdge.upper, "low"));
            other.beginChangeGesture();
            other.setValueNotifyingHost (p.getValue());
            other.endChangeGesture();
            st::gesture::nameStep (p, um);
        }
        const float hz = p.convertFrom0to1 (p.getValue());
        showBubbleOnLine (st::params::formatHz (hz), xForHz (hz));
    }
    else if (h.target == Target::listenLow || h.target == Target::listenHigh)
    {
        const bool high = h.target == Target::listenHigh;
        const auto s = proc.getBandSettings (b);
        auto& p = *valueOf (h);
        if (! wheel.turnBy (p, um, steps, high ? juce::Range<float> (s.scLowHz * limits::minWidth, limits::freqMax) : juce::Range<float> (limits::freqMin, s.scHighHz / limits::minWidth))) return;
        const float hz = p.convertFrom0to1 (p.getValue());
        showBubble (st::params::formatHz (hz), { xForHz (hz), listenY + 21.0f });
    }
    else if (h.target == Target::pill && e.mods.isCommandDown())
    {
        if (wheel.turnBy (*valueOf (h), um, steps)) showBubbleAtPill (dbText (proc.getBandSettings (b).gainDb), b);
    }
    else if (h.target == Target::pill || h.target == Target::body) wheel.turnBy (proc.param (ids::band (b, "range")), um, steps);
}

bool BandDisplay::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
    {
        if (selected < 0) return false;
        letGo();
        actions.removeBand (selected);
        selectFromHere (-1);
        return true;
    }
    if (key == juce::KeyPress::escapeKey && selected >= 0) { selectFromHere (-1); return true; }
    return false;
}

//==============================================================================
juce::PopupMenu BandDisplay::createBandMenu (int b, float hz)
{
    juce::PopupMenu menu;
    addBandItems (menu, b, hz);
    return menu;
}

void BandDisplay::addBandItems (juce::PopupMenu& menu, int b, float hz)
{
    using Item = juce::PopupMenu::Item;
    const auto s = proc.getBandSettings (b);
    const juce::Component::SafePointer<BandDisplay> safe (this);
    auto toggle = [safe, b] (const char* suffix, bool on, const char* name)
    {
        return [safe, b, suffix, on, name] { if (safe != nullptr) safe->actions.setValue (b, suffix, on ? 0.0f : 1.0f, name); };
    };

    juce::PopupMenu modes;
    menu.addItem (Item ("Solo").setTicked (s.solo).setAction (toggle ("solo", s.solo, "Solo")));
    menu.addItem (Item ("Mute").setTicked (s.mute).setAction (toggle ("mute", s.mute, "Mute")));
    menu.addItem (Item ("Bypass").setTicked (s.bypass).setAction (toggle ("bypass", s.bypass, "Bypass")));
    menu.addSeparator();
    const auto names = getModeNames();
    for (int i = 0; i < names.size(); ++i)
        modes.addItem (Item (names[i]).setTicked (s.mode == i).setAction ([safe, b, i] { if (safe != nullptr) safe->actions.setValue (b, "mode", (float) i, "Mode"); }));
    menu.addSubMenu ("Mode", modes);
    menu.addSeparator();

    const bool splits = hasFreeSlot() && hz > s.lowHz && hz < s.highHz && s.highHz >= s.lowHz * limits::minWidth * limits::minWidth;
    menu.addItem (Item ("Split here").setEnabled (splits).setAction ([safe, b, hz]
    {
        if (safe == nullptr) return;
        if (const int added = safe->actions.splitBand (b, hz); added >= 0) safe->selectFromHere (added);
    }));
    if (actions.joinedAbove (b) >= 0)
        menu.addItem (Item ("Pull apart from next").setAction ([safe, b] { if (safe != nullptr) safe->actions.separate (b); }));
    else
        menu.addItem (Item ("Join with next").setEnabled (actions.neighbourAbove (b) >= 0).setAction ([safe, b] { if (safe != nullptr) safe->actions.join (b); }));
    menu.addSeparator();
    menu.addItem (Item ("Copy settings").setAction ([safe, b] { if (safe != nullptr) juce::SystemClipboard::copyTextToClipboard (safe->actions.copySettings (b)); }));
    const auto clip = juce::SystemClipboard::getTextFromClipboard();
    menu.addItem (Item ("Paste settings").setEnabled (BandActions::isSettingsText (clip)).setAction ([safe, b, clip] { if (safe != nullptr) safe->actions.pasteSettings (b, clip); }));
    menu.addSeparator();
    menu.addItem (Item ("Remove").setAction ([safe, b]
    {
        if (safe == nullptr) return;
        safe->actions.removeBand (b);
        if (safe->selected == b) safe->selectFromHere (-1);
    }));
}

} // namespace stmb
