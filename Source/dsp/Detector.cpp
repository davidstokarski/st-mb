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
}

void Detector::setSettings (const BandSettings& b, int filterOrder, bool snap) noexcept
{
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
        fastRelease = coefficient (juce::jmax (10.0f, b.releaseMs * 0.35f), fs);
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
}

void Detector::process (const Vec2* input, int n, float* gain0, float* gain1, float* levelDb) noexcept
{
    if (! juce::exactlyEqual (low, lowTarget) || ! juce::exactlyEqual (high, highTarget))
    {
        const double a = 1.0 - std::exp (-n / (0.012 * fs));
        RangeFilter::approach (low, lowTarget, a);
        RangeFilter::approach (high, highTarget, a);
        designFilters();
    }

    // ---- the listening range of the chosen component
    float peak[2][64];
    const int sections = order / 2;
    const auto channels = (Channels) settings.channels;
    const bool stereo = channels == Channels::stereo;
    for (int i = 0; i < n; ++i)
    {
        Vec2 v = input[i];
        switch (channels)
        {
            case Channels::mid:    v = Vec2::all (0.5 * (v[0] + v[1])); break;
            case Channels::side:   v = Vec2::all (0.5 * (v[0] - v[1])); break;
            case Channels::left:   v = Vec2::all (v[0]); break;
            case Channels::right:  v = Vec2::all (v[1]); break;
            case Channels::stereo: break;
        }
        if (hasLow)  for (int s = 0; s < sections; ++s) v = state[(size_t) s].tick (coeffs[(size_t) s], v);
        if (hasHigh) for (int s = 0; s < sections; ++s) v = state[(size_t) (2 + s)].tick (coeffs[(size_t) (2 + s)], v);
        peak[0][i] = level * (float) std::abs (v[0]);
        peak[1][i] = level * (float) std::abs (v[1]);
    }

    // ---- highest peak of the last half period
    for (int i = 0; i < n; ++i)
    {
        for (int c = 0; c < 2; ++c)
        {
            running[c] = juce::jmax (running[c], peak[c][i]);
            peak[c][i] = juce::jmax (running[c], held[c]);
        }
        if (++blockCount >= blockLength)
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

        for (int i = start; i < end; ++i)
        {
            const float loudest = juce::jmax (peak[0][i], peak[1][i]);
            for (int c = 0; c < (two ? 2 : 1); ++c)
            {
                const float p = two ? peak[c][i] + link * (loudest - peak[c][i]) : loudest;
                if (! juce::exactlyEqual (p, lastPeak[c]))          // the held peak often stays the same for a while
                {
                    lastPeak[c] = p;
                    lastDb[c] = st::dsp::fastGainToDb (p, -120.0f);
                    lastTarget[c] = curve.gainDb (lastDb[c]);
                }
                const double goal = sign * lastTarget[c];
                double g = sign * gain[c];
                g += (goal < g ? att : rel) * (goal - g);
                gain[c] = sign * g;
                if (dual)
                {
                    double s = sign * slow[c];
                    s += (goal < s ? slowAttack : slowRelease) * (goal - s);
                    slow[c] = sign * s;
                    g = juce::jmin (g, s);
                }
                heard[c] = sign * g;
                out[c][i] = (float) heard[c];
            }
            if (! two) out[1][i] = out[0][i];
            levelDb[i] = two ? juce::jmax (lastDb[0], lastDb[1]) : lastDb[0];
        }
        if (! two) { gain[1] = gain[0]; slow[1] = slow[0]; heard[1] = heard[0]; lastPeak[1] = -1.0f; }
        for (auto& g : gain) if (std::abs (g) < 1.0e-9) g = 0.0;
        for (auto& g : slow) if (std::abs (g) < 1.0e-9) g = 0.0;
    }
}

} // namespace stmb
