#include "Detector.h"

namespace stmb
{

namespace
{
    inline float smoothstep01 (float x) noexcept { x = juce::jlimit (0.0f, 1.0f, x); return x * x * (3.0f - 2.0f * x); }

    /** min (a, b) with a rounded corner; exactly a or b further than k away from it. */
    inline float softMin (float a, float b, float k) noexcept
    {
        if (k <= 1.0e-6f) return juce::jmin (a, b);
        const float h = juce::jlimit (0.0f, 1.0f, 0.5f + 0.5f * (b - a) / k);
        return b + (a - b) * h - k * h * (1.0f - h);
    }

    /** dB beyond the threshold, through a quadratic knee. */
    inline float beyond (float over, float knee) noexcept
    {
        const float h = 0.5f * knee;
        if (over <= -h) return 0.0f;
        if (over >= h) return over;
        return (over + h) * (over + h) / (2.0f * knee);
    }
}

Curve Curve::resolve (const BandSettings& b) noexcept
{
    Curve c;
    c.mode = (Mode) juce::jlimit (0, 3, b.mode);
    c.threshold = b.thresholdDb;
    c.range = juce::jlimit (0.0f, limits::rangeMax, b.rangeDb);
    c.knee = juce::jmax (0.0f, b.kneeDb);
    const bool infinite = b.ratio >= limits::ratioInfinite;
    const float ratio = juce::jlimit (1.0f, 100.0f, b.ratio);
    // Compressing holds the level back (R dB in, 1 dB out), expanding drives it away (1 dB in, R dB out).
    const bool compressing = c.mode == Mode::compress || c.mode == Mode::compressUp;
    c.slope = compressing ? (infinite ? 1.0f : 1.0f - 1.0f / ratio) : ratio - 1.0f;
    return c;
}

float Curve::gainDb (float levelDb) const noexcept
{
    const bool above = mode == Mode::compress || mode == Mode::expandUp;
    float change = slope * beyond (above ? levelDb - threshold : threshold - levelDb, knee);
    if (mode == Mode::compressUp) change *= smoothstep01 ((levelDb + 92.0f) / 22.0f);   // don't pump up silence
    change = softMin (change, range, juce::jmin (1.5f, range));
    return (mode == Mode::compress || mode == Mode::expand) ? -change : change;
}

Curve Curve::between (const Curve& a, const Curve& b, float t) noexcept
{
    auto mix = [t] (float x, float y) { return x + t * (y - x); };
    return { b.mode, mix (a.threshold, b.threshold), mix (a.range, b.range), mix (a.slope, b.slope), mix (a.knee, b.knee) };
}

float Engine::staticGainDb (float levelDb, const BandSettings& b) noexcept { return Curve::resolve (b).gainDb (levelDb); }

//==============================================================================
void Detector::reset() noexcept
{
    for (auto& s : state) s = SectionState {};
    for (auto& b : blocks) b.fill (0.0f);
    for (int c = 0; c < 2; ++c) { running[c] = held[c] = 0.0f; gain[c] = slow[c] = heard[c] = 0.0; lastPeak[c] = -1.0f; }
    blockCount = blockIndex = 0;
    speedLimit = 1.0;
    if (ready) designFilters();     // the running form takes the cleared state over
}

void Detector::setSettings (const BandSettings& b, int filterOrder, bool snap) noexcept
{
    if (! snap && ready && filterOrder == orderGiven && b == settings) return;   // asked for every 64 samples
    orderGiven = filterOrder;
    const auto before = settings;
    settings = b;

    // The filters stop at 24 dB/oct: at 48 they would hold the detector back twice as long (about 8 ms at 100 Hz), and
    // an attack that comes late is worse than a little more of the neighbours.
    const int newOrder = juce::jmin (4, filterOrder);
    const bool custom = b.source == (int) Source::custom || b.source == (int) Source::sidechainCustom;
    const float lo = custom ? b.scLowHz : b.lowHz, hi = juce::jmax (custom ? b.scHighHz : b.highHz, lo * 1.01f);
    const bool lowOn = ! isOpenLow (lo), highOn = ! isOpenHigh (hi);
    const bool reshaped = newOrder != order || lowOn != hasLow || highOn != hasHigh;

    if (snap || reshaped || ! juce::exactlyEqual ((double) lo, lowTarget) || ! juce::exactlyEqual ((double) hi, highTarget))
    {
        unload();
        if (lowOn && ! hasLow) state[0] = state[1] = SectionState {};
        if (highOn && ! hasHigh) state[2] = state[3] = SectionState {};
        order = newOrder;  hasLow = lowOn;  hasHigh = highOn;
        lowTarget = lo;    highTarget = hi;
        if (snap) { low = lo; high = hi; }
        designFilters();
        blockLength = juce::jmax (1, (int) std::ceil (fs * juce::jlimit (0.001, 0.014, 0.55 / lo) / 8.0));
    }

    const auto goal = Curve::resolve (b);
    if (snap) { curve = curveFrom = curveTarget = goal; curveAt = 1.0f; }
    else if (! (goal == curveTarget)) { curveFrom = curve; curveTarget = goal; curveAt = 0.0f; }

    if (snap || ! juce::exactlyEqual (b.attackMs, before.attackMs) || ! juce::exactlyEqual (b.releaseMs, before.releaseMs))
    {
        attack = coefficient (b.attackMs, fs);
        release = coefficient (b.releaseMs, fs);
        // (not below 10 ms, but for a release below 5 ms, which comes down to it from there)
        fastRelease = coefficient (juce::jmax (b.releaseMs < limits::releaseMin ? juce::jmin (10.0f, b.releaseMs * 2.0f) : 10.0f, b.releaseMs * 0.35f), fs);
        slowAttack = coefficient (juce::jlimit (150.0f, 1500.0f, b.releaseMs * 10.0f), fs);
        slowRelease = coefficient (b.releaseMs * 3.0f, fs);
    }
    if (! snap && (b.mode != before.mode || b.autoRelease != before.autoRelease || b.channels != before.channels || b.source != before.source || reshaped))
    {
        speedLimit = coefficient (40.0, fs);
        for (int c = 0; c < 2; ++c) slow[c] = gain[c] = heard[c];   // both stages go on from what is heard now
    }
}

void Detector::designFilters() noexcept
{
    const int n = order / 2;
    for (int i = 0; i < n; ++i)
    {
        damping[i] = butterworthDamping (order, i);
        if (hasLow)  coeffs[(size_t) i] = RangeFilter::cut (true, low, fs, damping[i]);
        if (hasHigh) coeffs[(size_t) (2 + i)] = RangeFilter::cut (false, high, fs, damping[i]);
    }
    // A narrow range loses level between its own skirts: take it back, so a tone in the middle reads its true level.
    const double r = std::pow (std::sqrt (low / high), 2.0 * order);
    level = (float) ((hasLow && hasHigh) ? 1.0 + r : 1.0);

    int count = 0;
    if (hasLow)  for (int i = 0; i < n; ++i) which[count++] = i;
    if (hasHigh) for (int i = 0; i < n; ++i) which[count++] = 2 + i;
    cuts.load (coeffs.data(), state.data(), which, count);
    ready = true;
}

void Detector::approach (double& from, double goal, double up, double down, double sign, float* out, int n) noexcept
{
    // it never passes the goal, so the speed is the same all the way
    const double speed = goal < from ? up : down;
    if (n < 4)
    {
        double g = from;
        for (int i = 0; i < n; ++i) { g += speed * (goal - g); out[i] = (float) (sign * g); }
        from = g;
        return;
    }
    // two samples at a time
    const double keep = 1.0 - speed, step = speed * goal, one = from * keep + step, two = one * keep + step;
    const Vec2 keep2 = pair (keep * keep), step2 = pair (step * keep + step), s = pair (sign);
    Vec2 g = pair (one, two);
    int i = 0;
    for (; i + 2 <= n; i += 2)
    {
        const Vec2 o = s * g;
        out[i] = (float) o[0];
        out[i + 1] = (float) o[1];
        from = g[1];
        g = g * keep2 + step2;
    }
    if (i < n) { from = from * keep + step; out[i] = (float) (sign * from); }
}

void Detector::process (const Vec2* input, int n, float* gain0, float* gain1, float* levelDb) noexcept
{
    if (! juce::exactlyEqual (low, lowTarget) || ! juce::exactlyEqual (high, highTarget))
    {
        const double a = 1.0 - std::exp (-n / (0.012 * fs));
        RangeFilter::approach (low, lowTarget, a);
        RangeFilter::approach (high, highTarget, a);
        unload();
        designFilters();
    }

    // ---- the listening range of the chosen component
    float peak[2][64];
    const auto channels = (Channels) settings.channels;
    const bool stereo = channels == Channels::stereo;
    Vec2 part[64];
    switch (channels)
    {
        case Channels::mid:    for (int i = 0; i < n; ++i) part[i] = pair (0.5 * (input[i][0] + input[i][1])); input = part; break;
        case Channels::side:   for (int i = 0; i < n; ++i) part[i] = pair (0.5 * (input[i][0] - input[i][1])); input = part; break;
        case Channels::left:   for (int i = 0; i < n; ++i) part[i] = firstOf (input[i]);  input = part; break;
        case Channels::right:  for (int i = 0; i < n; ++i) part[i] = secondOf (input[i]); input = part; break;
        case Channels::stereo: break;
    }
    {
        Vec2 heardNow[64];
        cuts.run (input, n, [&heardNow] (int i, Vec2 v) { heardNow[i] = v; });
        const double g = (double) level * cuts.getGain();
        for (int i = 0; i < n; ++i) peak[0][i] = (float) std::abs (g * heardNow[i][0]);
        for (int i = 0; i < n; ++i) peak[1][i] = (float) std::abs (g * heardNow[i][1]);
    }

    // ---- highest peak of the last half period
    for (int i = 0; i < n;)
    {
        const int len = juce::jmin (n - i, juce::jmax (1, blockLength - blockCount));   // (a moved edge may have made it shorter)
        for (int c = 0; c < 2; ++c)
        {
            float* p = peak[c] + i;
            const float top = st::dsp::peakOf (p, len);
            if (top <= held[c] && running[c] <= held[c])        // nothing new: that is most of the time
            {
                running[c] = juce::jmax (running[c], top);
                std::fill (p, p + len, held[c]);
                continue;
            }
            float r = running[c];
            const float h = held[c];
            for (int k = 0; k < len; ++k) { r = p[k] > r ? p[k] : r; p[k] = r > h ? r : h; }
            running[c] = r;
        }
        i += len;
        blockCount += len;
        if (blockCount >= blockLength)
        {
            blockCount = 0;
            for (int c = 0; c < 2; ++c)
            {
                auto& b = blocks[(size_t) c];
                b[(size_t) blockIndex] = running[c];
                running[c] = 0.0f;
                held[c] = *std::max_element (b.begin(), b.end());
            }
            blockIndex = (blockIndex + 1) & 7;
        }
    }

    // ---- gain change
    const auto mode = curveTarget.mode;
    const double sign = (mode == Mode::compress || mode == Mode::compressUp) ? 1.0 : -1.0;   // a rising level moves sign * change down
    const float link = juce::jlimit (0.0f, 1.0f, settings.link);
    const bool two = stereo && link < 1.0f, dual = settings.autoRelease;
    float* out[2] = { gain0, gain1 };

    for (int start = 0, end = 0; start < n; start = end)
    {
        end = juce::jmin (n, start + 16);
        if (curveAt < 1.0f)
        {
            end = juce::jmin (n, start + (fs < 50000.0 ? 2 : fs < 100000.0 ? 4 : 8));      // short steps: a quick attack would follow longer ones as stairs
            curveAt += (float) ((end - start) / (0.025 * fs));
            curve = curveAt >= 1.0f ? curveTarget : Curve::between (curveFrom, curveTarget, curveAt);
            lastPeak[0] = lastPeak[1] = -1.0f;
        }
        double att = attack, rel = dual ? fastRelease : release;
        if (speedLimit < 1.0)
        {
            att = juce::jmin (att, speedLimit);
            rel = juce::jmin (rel, speedLimit);
            speedLimit *= std::exp2 ((end - start) / (0.005 * fs));
        }

        for (int i = start, until = end; i < end; i = until)
        {
            // the held peak often stays the same for a while: then the goal does, too
            const float p0 = peak[0][i], p1 = peak[1][i];
            until = i + 1;
            while (until < end && juce::exactlyEqual (peak[0][until], p0) && juce::exactlyEqual (peak[1][until], p1)) ++until;
            const int len = until - i;

            const float loudest = juce::jmax (p0, p1);
            for (int c = 0; c < (two ? 2 : 1); ++c)
            {
                const float own = c == 0 ? p0 : p1, p = two ? own + link * (loudest - own) : loudest;
                if (! juce::exactlyEqual (p, lastPeak[c]))
                {
                    lastPeak[c] = p;
                    lastDb[c] = st::dsp::fastGainToDb (p, -120.0f);
                    lastTarget[c] = curve.gainDb (lastDb[c]);
                }
                const double goal = sign * lastTarget[c];
                double g = sign * gain[c];
                if (! dual)
                {
                    approach (g, goal, att, rel, sign, out[c] + i, len);
                    gain[c] = sign * g;
                    heard[c] = gain[c];
                    continue;
                }
                double s = sign * slow[c], now = g;
                for (int k = i; k < until; ++k)
                {
                    g += (goal < g ? att : rel) * (goal - g);
                    s += (goal < s ? slowAttack : slowRelease) * (goal - s);
                    now = juce::jmin (g, s);
                    out[c][k] = (float) (sign * now);
                }
                gain[c] = sign * g;
                slow[c] = sign * s;
                heard[c] = sign * now;
            }
            const float shown = two ? juce::jmax (lastDb[0], lastDb[1]) : lastDb[0];
            for (int k = i; k < until; ++k) levelDb[k] = shown;
            if (! two) std::copy (out[0] + i, out[0] + until, out[1] + i);
        }
        if (! two) { gain[1] = gain[0]; slow[1] = slow[0]; heard[1] = heard[0]; lastPeak[1] = -1.0f; }
        for (auto& g : gain) if (std::abs (g) < 1.0e-9) g = 0.0;
        for (auto& g : slow) if (std::abs (g) < 1.0e-9) g = 0.0;
    }
}

} // namespace stmb
