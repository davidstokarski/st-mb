#include "Engine.h"
#include "Detector.h"
#include "HalfBand.h"
#include "LinearSplitter.h"

namespace stmb
{

namespace
{
    constexpr int kSub = 64;          // samples per inner block
    constexpr int kMaxOs = 4;

    using FirstStage = HalfBand<28>;  // 48 kHz: flat to 21 kHz, images 100 dB down
    using SecondStage = HalfBand<8>;

    /** What depends on sample rate, phase mode and oversampling. */
    struct Config
    {
        int os = 1, osLatency = 0, osUpLatency = 0;                 // latencies in samples at the base rate
        int firLength = 0, partition = 0, firLatency = 0;           // lengths at the oversampled rate

        static Config make (double fs, Phase phase, int quality) noexcept
        {
            Config c;
            c.os = 1 << juce::jlimit (0, 2, quality);
            while (c.os > 1 && fs * c.os > 400000.0) c.os /= 2;
            if (c.os == 2) { c.osLatency = FirstStage::roundTrip; c.osUpLatency = (FirstStage::roundTrip + 1) / 2; }
            if (c.os == 4) { c.osLatency = FirstStage::roundTrip + (SecondStage::roundTrip + 1) / 2; c.osUpLatency = (FirstStage::roundTrip + 1) / 2 + (SecondStage::roundTrip + 1) / 4; }
            if (phase == Phase::linear)
            {
                int rate = 1;
                while (fs / rate > 50000.0) rate *= 2;
                c.firLength = 8192 * rate * c.os;                   // 170 ms: edges down to 30 Hz keep their shape
                c.partition = 512 * rate * c.os;
                c.firLatency = 4096 * rate;
            }
            return c;
        }
        int latency() const noexcept { return osLatency + firLatency; }
    };

    int lookaheadSamples (const BandSettings& b, double fs) noexcept
    {
        return b.used && ! b.bypass ? (int) std::lround (juce::jlimit (0.0f, limits::lookaheadMaxMs, b.lookaheadMs) * 0.001 * fs) : 0;
    }

    float strongest (float a, float b) noexcept { return std::abs (b) > std::abs (a) ? b : a; }

    /** A value that moves in a straight line to 0 or 1. */
    struct Ramp
    {
        float now = 0.0f, before = 0.0f;
        /** One step of `amount`; `before` is where it was. */
        void advance (bool up, float amount) noexcept { before = now; now = juce::jlimit (0.0f, 1.0f, now + (up ? amount : -amount)); }
        void snap (bool up) noexcept { now = before = up ? 1.0f : 0.0f; }
        bool still() const noexcept { return juce::exactlyEqual (now, before); }
    };
}

Ranges Ranges::audible (const EngineSettings& s, bool& everything) noexcept
{
    struct Span { float lo, hi; };
    std::array<Span, kMax * 2> spans {};
    int n = 0;
    bool anySolo = false, anyMute = false;
    auto spanOf = [] (const BandSettings& b) { return Span { isOpenLow (b.lowHz) ? 0.0f : b.lowHz, isOpenHigh (b.highHz) ? 1.0e9f : b.highHz }; };
    for (auto& b : s.bands)
    {
        if (! b.used) continue;
        anyMute = anyMute || b.mute;
        if (b.solo) { anySolo = true; spans[(size_t) n++] = spanOf (b); }
    }
    everything = ! anySolo && ! anyMute;
    Ranges r;
    if (everything) return r;
    if (! anySolo) spans[(size_t) n++] = { 0.0f, 1.0e9f };

    // ranges that touch or overlap become one
    std::sort (spans.begin(), spans.begin() + n, [] (const Span& a, const Span& b) { return a.lo < b.lo; });
    int m = 0;
    for (int i = 1; i < n; ++i)
    {
        if (spans[(size_t) i].lo <= spans[(size_t) m].hi * 1.001f) spans[(size_t) m].hi = juce::jmax (spans[(size_t) m].hi, spans[(size_t) i].hi);
        else spans[(size_t) ++m] = spans[(size_t) i];
    }
    n = m + 1;

    // cut the muted ones out
    for (auto& b : s.bands)
    {
        if (! b.used || ! b.mute) continue;
        const auto cut = spanOf (b);
        std::array<Span, kMax * 2> next {};
        int k = 0;
        for (int i = 0; i < n; ++i)
        {
            const auto a = spans[(size_t) i];
            if (cut.hi <= a.lo || cut.lo >= a.hi) { next[(size_t) k++] = a; continue; }
            if (cut.lo > a.lo * 1.001f) next[(size_t) k++] = { a.lo, cut.lo };
            if (cut.hi * 1.001f < a.hi) next[(size_t) k++] = { cut.hi, a.hi };
        }
        spans = next;
        n = k;
    }
    r.count = juce::jmin (n, kMax);
    for (int i = 0; i < r.count; ++i) { r.low[(size_t) i] = spans[(size_t) i].lo; r.high[(size_t) i] = spans[(size_t) i].hi; }
    return r;
}

//==============================================================================
struct Engine::Impl
{
    // ---- configuration
    std::atomic<double> fs { 48000.0 };
    Phase phase = Phase::zeroLatency;
    int quality = 0, channels = 2;
    Config config;
    std::atomic<int> latency { 0 };
    std::atomic<bool> offline { false };
    bool prepared = false;

    EngineSettings settings, given;                   // as used; as they came in
    // what follows from them, worked out when they change
    float inputGain = 1.0f, outputGain = 1.0f;
    Ranges audible;
    bool everything = true;
    LinearSplitter::Spec spec;
    bool snap = true;                                 // the next block starts at its settings, without gliding there

    // ---- histories at the base rate, all written at `pos`
    struct Ring
    {
        std::vector<float> data;

        /** n samples from `at` on are one or two pieces in a row: use (first index, how many come before it, length). */
        template <typename Use> void pieces (juce::uint32 at, int n, Use&& use) const noexcept
        {
            const size_t begin = at & (data.size() - 1);
            const int head = (int) juce::jmin ((size_t) n, data.size() - begin);
            use (begin, 0, head);
            if (head < n) use ((size_t) 0, head, n - head);
        }
        void write (juce::uint32 at, const float* x, int n) noexcept
        {
            pieces (at, n, [&] (size_t to, int from, int len) { std::copy (x + from, x + from + len, data.data() + to); });
        }
        void fill (juce::uint32 at, float v, int n) noexcept
        {
            pieces (at, n, [&] (size_t to, int, int len) { std::fill (data.data() + to, data.data() + to + len, v); });
        }
        void read (juce::uint32 at, float* out, int n) const noexcept
        {
            pieces (at, n, [&] (size_t from, int to, int len) { std::copy (data.data() + from, data.data() + from + len, out + to); });
        }
    };
    std::array<Ring, 2> raw, gained;
    juce::uint32 pos = 0;

    /** Where everything is read. Two sets: a lookahead change cross-fades from one to the other. */
    struct Delays
    {
        int audio = 0;                                // lookahead of the whole plug-in
        std::array<int, kMaxBands> gain {};
        bool operator== (const Delays& o) const noexcept { return audio == o.audio && gain == o.gain; }
    };
    Delays wanted, delays, nextDelays;
    Ramp delayFade;
    bool delayFading = false;

    // ---- bands
    struct Voice
    {
        BandShelves shelves; Ramp amount; bool on = false; Vec2 lastGain = pair (0.0);
        // Delta: the same without the band's fixed Gain
        BandShelves own; bool ownRuns = false; Vec2 lastOwn = pair (0.0);
    };
    struct Band
    {
        Detector detector;
        std::array<Voice, 2> voices;                  // a new slope or channel choice fades in while the old one fades out
        int voice = 0;
        Ramp amount;                                  // used and not bypassed
        st::dsp::LinearSmoother gain;
        double low = 200.0, high = 1200.0;            // gliding edges
        std::array<Ring, 2> change;
        Ring fixed, level;                            // amount * gain; detector level
        int quiet = 1 << 30;                          // samples since the band last did anything
        int blank = 0;                                // samples of nothing its histories have got in a row
        bool active = false;
        Ramp solo, mute;

        // gains of this inner block: dB per lane, and for Linear Phase linear gains per voice and lane at the high rate
        float db[2][kSub];
        float lin[2][2][kSub * kMaxOs];
        float lastLin[2][2] { { 1.0f, 1.0f }, { 1.0f, 1.0f } };
        bool voiceOn[2] {};
        // Delta: the same without the band's fixed Gain
        float ownDb[2][kSub];
        float ownLin[2][2][kSub * kMaxOs];
        float lastOwnLin[2][2] {};
    };
    std::array<Band, kMaxBands> bands;

    // ---- the rest
    struct Audition { RangeFilter filter; bool pass = true, on = false; Ramp amount; };
    std::array<Audition, 2> auditions;
    int audition = 0;
    Ramp anySolo;

    FirstStage first;
    SecondStage second;
    float between[2] {};                              // one sample at 2x: makes the 4x round trip a whole number
    LinearSplitter splitter;

    st::dsp::LinearSmoother inGain, outGain, mix, bypass;
    Ramp delta;
    bool deltaRuns = false;

    float osAudio[2][kSub * kMaxOs], osScratch[2][kSub * 2], wet[2][kSub * kMaxOs];
    Vec2 lanes[kSub * kMaxOs], before[kSub * kMaxOs], heard[kSub * kMaxOs], ownLanes[kSub * kMaxOs];

    //==========================================================================
    void prepareAll()
    {
        const double rate = fs.load();
        config = Config::make (rate, phase, quality);
        settingsChanged();
        const int maxLook = (int) std::ceil (limits::lookaheadMaxMs * 0.001 * rate) + 1;
        const auto size = (size_t) juce::nextPowerOfTwo (maxLook + config.latency() + 2 * kSub);
        for (auto* set : { &raw, &gained }) for (auto& r : *set) r.data.assign (size, 0.0f);
        for (auto& b : bands)
        {
            for (auto& r : b.change) r.data.assign (size, 0.0f);
            b.fixed.data.assign (size, 0.0f);
            b.level.data.assign (size, 0.0f);
            b.detector.prepare (rate);
            b.gain.prepare (rate, 20.0);
        }
        for (auto* s : { &inGain, &outGain, &mix, &bypass }) s->prepare (rate, 20.0);
        if (config.firLength > 0) splitter.prepare (config.firLength, config.partition, rate * config.os, spec);
        else splitter.release();
        latency.store (latencyOf (phase, quality, settings));
        prepared = true;
        resetState();
    }

    void settingsChanged() noexcept
    {
        inputGain = st::dsp::dbToGain (settings.inputDb);
        outputGain = st::dsp::dbToGain (settings.outputDb);
        audible = Ranges::audible (settings, everything);
        spec = LinearSplitter::Spec::from (settings);
        wanted = wantedDelays();
    }

    int latencyOf (Phase p, int q, const EngineSettings& s) const noexcept
    {
        const double rate = fs.load();
        int look = 0;
        for (auto& b : s.bands) look = juce::jmax (look, lookaheadSamples (b, rate));
        return look + Config::make (rate, p, q).latency();
    }

    void resetState() noexcept
    {
        for (auto* set : { &raw, &gained }) for (auto& r : *set) std::fill (r.data.begin(), r.data.end(), 0.0f);
        for (auto& b : bands)
        {
            for (auto& r : b.change) std::fill (r.data.begin(), r.data.end(), 0.0f);
            std::fill (b.fixed.data.begin(), b.fixed.data.end(), 0.0f);
            std::fill (b.level.data.begin(), b.level.data.end(), -120.0f);
            b.detector.reset();
            b.active = false;
            b.quiet = 1 << 30;
            b.blank = (int) raw[0].data.size();
            for (auto& v : b.voices) v.on = false;
        }
        for (auto& a : auditions) a.on = false;
        first.reset();
        second.reset();
        between[0] = between[1] = 0.0f;
        if (config.firLength > 0) splitter.reset();
        delayFading = false;
        snap = true;
    }

    //==========================================================================
    Delays wantedDelays() const noexcept
    {
        const double rate = fs.load();
        Delays d;
        std::array<int, kMaxBands> own {};
        for (size_t b = 0; b < kMaxBands; ++b) { own[b] = lookaheadSamples (settings.bands[b], rate); d.audio = juce::jmax (d.audio, own[b]); }
        for (size_t b = 0; b < kMaxBands; ++b) d.gain[b] = d.audio - own[b] + config.osUpLatency + config.firLatency;
        return d;
    }

    /** Reads n samples written `delay` samples ago (the two settings cross-faded while a change is on its way). */
    void readBack (const Ring& r, float* out, int n, int delayNow, int delayNext) const noexcept
    {
        r.read (pos - (juce::uint32) delayNow, out, n);
        if (! delayFading || delayNow == delayNext) return;
        const size_t mask = r.data.size() - 1;
        const auto b = pos - (juce::uint32) delayNext;
        const float step = (delayFade.now - delayFade.before) / (float) n;
        float f = delayFade.before;
        for (int i = 0; i < n; ++i) { f += step; out[i] += f * (r.data[(b + (juce::uint32) i) & mask] - out[i]); }
    }

    //==========================================================================
    void process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* side, int n, std::array<BandMeter, kMaxBands>& show) noexcept
    {
        std::array<float, kMaxBands> strongestChange {}, loudest;
        loudest.fill (-120.0f);
        for (int at = 0; at < n; at += kSub) block (main, side, at, juce::jmin (kSub, n - at), strongestChange, loudest);
        for (size_t b = 0; b < kMaxBands; ++b)
        {
            // a band that changes nothing rests at 0, also while its last gains are still on their way out
            const bool rests = ! settings.bands[b].used || settings.bands[b].bypass || settings.bypass;
            show[b].gainChangeDb.store (rests ? 0.0f : strongestChange[b], std::memory_order_relaxed);
            show[b].levelDb.store (loudest[b], std::memory_order_relaxed);
        }
    }

    void block (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* side, int at, int n,
                std::array<float, kMaxBands>& strongestChange, std::array<float, kMaxBands>& loudest) noexcept
    {
        const double rate = fs.load (std::memory_order_relaxed);
        const bool stereo = main.getNumChannels() > 1 && channels > 1;
        float* io[2] = { main.getWritePointer (0, at), stereo ? main.getWritePointer (1, at) : nullptr };
        const bool starting = snap;
        snap = false;

        if (starting)
        {
            inGain.setCurrentAndTarget (inputGain);
            outGain.setCurrentAndTarget (outputGain);
            mix.setCurrentAndTarget (juce::jlimit (0.0f, 1.0f, settings.mix));
            bypass.setCurrentAndTarget (settings.bypass ? 1.0f : 0.0f);
            delays = wanted;
        }
        inGain.setTarget (inputGain);
        outGain.setTarget (outputGain);
        mix.setTarget (juce::jlimit (0.0f, 1.0f, settings.mix));
        bypass.setTarget (settings.bypass ? 1.0f : 0.0f);
        if (starting) delta.snap (settings.delta); else delta.advance (settings.delta, (float) (n / (0.02 * rate)));
        deltaRuns = delta.now > 0.0f || delta.before > 0.0f;
        if (! deltaRuns) for (auto& b : bands) for (auto& v : b.voices) v.ownRuns = false;

        // ---- input (never pass on what would poison the filters)
        float x[2][kSub];
        for (int c = 0; c < 2; ++c)
        {
            const float* in = io[stereo ? c : 0];
            for (int i = 0; i < n; ++i)
            {
                const float v = in[i], low = v < -1.0e6f ? -1.0e6f : v;
                x[c][i] = low >= -1.0e6f ? (low > 1.0e6f ? 1.0e6f : low) : 0.0f;      // not a number: 0
            }
            raw[(size_t) c].write (pos, x[c], n);
        }
        if (inGain.isSmoothing()) for (int i = 0; i < n; ++i) { const float g = inGain.getNext(); x[0][i] *= g; x[1][i] *= g; }
        else if (const float g = inGain.getCurrent(); ! juce::exactlyEqual (g, 1.0f)) for (auto& c : x) for (int i = 0; i < n; ++i) c[i] *= g;
        for (size_t c = 0; c < 2; ++c) gained[c].write (pos, x[c], n);

        // ---- lookahead changes
        if (! delayFading)
        {
            nextDelays = wanted;
            if (! (nextDelays == delays)) { delayFading = true; delayFade.snap (false); }
        }
        if (delayFading) delayFade.advance (true, (float) (n / (0.012 * rate)));

        runDetectors (x, side, at, n, stereo, starting);

        // ---- the part that is worked on
        for (size_t c = 0; c < 2; ++c) readBack (gained[c], osAudio[c], n, delays.audio, nextDelays.audio);
        const int os = config.os, m = n * os;
        if (os > 1)
            for (int c = 0; c < 2; ++c)
            {
                first.up (c, osAudio[c], os == 2 ? wet[c] : osScratch[c], n);
                if (os == 4) second.up (c, osScratch[c], wet[c], 2 * n);
                std::copy (wet[c], wet[c] + m, osAudio[c]);
            }

        const float mix0 = mix.getCurrent(), mix1 = mix.skip (n);
        float keep0 = 1.0f, keep1 = 1.0f;             // how much of the plain, delayed signal the output keeps
        if (phase == Phase::linear) linearPath (n, m, mix0, mix1, keep0, keep1, starting);
        else                        zeroLatencyPath (n, m, mix0, mix1, keep0, keep1, starting);

        // ---- `wet` now holds the output minus the kept signal (or the output itself when nothing has to be resampled)
        float y[2][kSub];
        if (os == 1 && phase == Phase::zeroLatency) for (int c = 0; c < 2; ++c) std::copy (wet[c], wet[c] + n, y[c]);
        else
        {
            if (os > 1) downsample (n);
            const float step = (keep1 - keep0) / (float) n;
            for (size_t c = 0; c < 2; ++c)
            {
                readBack (gained[c], y[c], n, delays.audio + config.latency(), nextDelays.audio + config.latency());
                if (juce::exactlyEqual (keep0, 1.0f) && juce::exactlyEqual (keep1, 1.0f)) { for (int i = 0; i < n; ++i) y[c][i] += wet[c][i]; continue; }
                float k = keep0;
                for (int i = 0; i < n; ++i) { k += step; y[c][i] = (juce::exactlyEqual (k, 1.0f) ? y[c][i] : k * y[c][i]) + wet[c][i]; }
            }
        }

        // ---- output, bypass
        const int outputs = stereo ? 2 : 1;
        if (bypass.isSmoothing() || outGain.isSmoothing() || bypass.getCurrent() > 0.0f || deltaRuns)
        {
            float dl = delta.before;
            const float dlStep = (delta.now - delta.before) / (float) n;
            float dry[2][kSub];
            for (size_t c = 0; c < 2; ++c) readBack (raw[c], dry[c], n, delays.audio + config.latency(), nextDelays.audio + config.latency());
            for (int i = 0; i < n; ++i)
            {
                dl += dlStep;
                const float made = outGain.getNext(), g = deltaRuns ? made + dl * (1.0f - made) : made, b = bypass.getNext();
                for (int c = 0; c < outputs; ++c)
                {
                    const float v = y[c][i] * g;
                    io[c][i] = b >= 1.0f ? dry[c][i] : v + b * (dry[c][i] - v);
                }
            }
        }
        else
        {
            const float g = outGain.getCurrent();
            for (int c = 0; c < outputs; ++c) for (int i = 0; i < n; ++i) io[c][i] = y[c][i] * g;
        }
        float sum = 0.0f;                             // not a number or far too loud: both show up in it
        for (int c = 0; c < outputs; ++c)
        {
            float part[8] {};
            int i = 0;
            for (; i + 8 <= n; i += 8) for (int k = 0; k < 8; ++k) part[k] += std::abs (io[c][i + k]);
            for (; i < n; ++i) part[0] += std::abs (io[c][i]);
            for (float p : part) sum += p;
        }

        // ---- meters, read where the audio is
        for (size_t b = 0; b < kMaxBands; ++b)
        {
            auto& band = bands[b];
            if (! band.active) continue;
            float change[2][kSub], lvl[kSub];
            for (size_t c = 0; c < 2; ++c) readBack (band.change[c], change[c], n, delays.gain[b], nextDelays.gain[b]);
            readBack (band.level, lvl, n, delays.gain[b], nextDelays.gain[b]);
            for (auto& c : change)
            {
                float down = 0.0f, up = 0.0f;
                for (int i = 0; i < n; ++i) { down = c[i] < down ? c[i] : down; up = c[i] > up ? c[i] : up; }
                strongestChange[b] = strongest (strongest (strongestChange[b], down), up);
            }
            float top = loudest[b];
            for (int i = 0; i < n; ++i) top = lvl[i] > top ? lvl[i] : top;
            loudest[b] = top;
        }

        if (delayFading && delayFade.now >= 1.0f) { delays = nextDelays; delayFading = false; }
        pos += (juce::uint32) n;

        if (! (std::abs (sum) < 1.0e30f))             // cannot happen; if it does, recover instead of staying silent
        {
            for (int c = 0; c < (stereo ? 2 : 1); ++c) std::fill (io[c], io[c] + n, 0.0f);
            resetState();
        }
    }

    //==========================================================================
    void runDetectors (const float (&x)[2][kSub], const juce::AudioBuffer<float>* side, int at, int n, bool stereo, bool starting) noexcept
    {
        const double rate = fs.load (std::memory_order_relaxed);
        const int order = slopeOrder ((Slope) settings.slope);
        const float ramp = (float) (n / (0.02 * rate));
        Vec2 mainPairs[kSub], sidePairs[kSub];
        bool mainReady = false;
        const int sideChannels = side != nullptr ? side->getNumChannels() : 0;
        const bool sideMono = sideChannels == 1;
        bool sideReady = false;

        for (size_t b = 0; b < kMaxBands; ++b)
        {
            auto& band = bands[b];
            auto s = settings.bands[b];
            const bool on = s.used && ! s.bypass;

            if (on && ! band.active)
            {
                band.active = true;
                band.blank = 0;
                band.detector.setSettings (s, order, true);
                band.detector.reset();
                band.gain.setCurrentAndTarget (s.gainDb);
                band.low = s.lowHz;
                band.high = s.highHz;
                band.voices[0].on = band.voices[1].on = false;
                band.amount.snap (false);
            }
            if (! band.active)
            {
                if (band.blank >= (int) raw[0].data.size()) continue;      // there is nothing else left in them
                for (auto& r : band.change) r.fill (pos, 0.0f, n);
                band.fixed.fill (pos, 0.0f, n);
                band.level.fill (pos, -120.0f, n);
                band.blank += n;
                continue;
            }

            if (starting) { band.amount.snap (on); band.gain.setCurrentAndTarget (s.gainDb); }
            else band.amount.advance (on, ramp);
            band.gain.setTarget (s.gainDb);

            // a mono side chain is heard as it is, whatever component the band works on
            const bool external = s.source == (int) Source::sidechain || s.source == (int) Source::sidechainCustom;
            if (external && sideMono) s.channels = (int) Channels::left;
            if (external && ! sideReady)
            {
                for (int i = 0; i < n; ++i)
                {
                    float v[2] {};
                    for (int c = 0; c < juce::jmin (2, sideChannels); ++c)
                    {
                        const float in = side->getSample (c, at + i);
                        v[c] = std::isnan (in) ? 0.0f : juce::jlimit (-1.0e6f, 1.0e6f, in);
                    }
                    sidePairs[i] = pair (v[0], sideMono ? v[0] : v[1]);
                }
                sideReady = true;
            }

            if (! external && ! mainReady)
            {
                for (int i = 0; i < n; ++i) mainPairs[i] = pair (x[0][i], x[1][i]);
                mainReady = true;
            }

            float change[2][kSub], level[kSub], fixed[kSub];
            band.detector.setSettings (s, order, starting);
            band.detector.process (external ? sidePairs : mainPairs, n, change[0], change[1], level);

            const float step = (band.amount.now - band.amount.before) / (float) n;
            float a = band.amount.before;
            if (band.amount.still() && a >= 1.0f && ! band.gain.isSmoothing()) std::fill (fixed, fixed + n, band.gain.getCurrent());
            else for (int i = 0; i < n; ++i)
            {
                a += step;
                fixed[i] = a * band.gain.getNext();
                change[0][i] *= a;
                change[1][i] *= a;
            }
            if (! stereo && settings.bands[b].channels == (int) Channels::side)     // a mono signal has no side
                for (auto& c : change) std::fill (c, c + n, 0.0f);
            for (size_t c = 0; c < 2; ++c) band.change[c].write (pos, change[c], n);
            band.fixed.write (pos, fixed, n);
            band.level.write (pos, level, n);

            // a band that was switched off is finished once its last gains have reached the audio
            band.quiet = on || band.amount.now > 0.0f ? 0 : band.quiet + n;
            if (band.quiet > (int) raw[0].data.size()) { band.active = false; band.voices[0].on = band.voices[1].on = false; continue; }

            readBack (band.change[0], band.db[0], n, delays.gain[b], nextDelays.gain[b]);
            readBack (band.change[1], band.db[1], n, delays.gain[b], nextDelays.gain[b]);
            readBack (band.fixed, fixed, n, delays.gain[b], nextDelays.gain[b]);
            if (deltaRuns) for (size_t c = 0; c < 2; ++c) std::copy (band.db[c], band.db[c] + n, band.ownDb[c]);
            for (int i = 0; i < n; ++i) { band.db[0][i] += fixed[i]; band.db[1][i] += fixed[i]; }

            // ---- slope, channels or an opened side changed: fade a new voice in, the old one out
            BandShelves::Key key;
            key.channels = settings.bands[b].channels;
            if (phase == Phase::zeroLatency) { key.order = order; key.lowOpen = isOpenLow (s.lowHz); key.highOpen = isOpenHigh (s.highHz); }
            auto& current = band.voices[(size_t) band.voice];
            auto& other = band.voices[(size_t) (1 - band.voice)];
            auto startVoice = [&] (int v, bool full)
            {
                auto& voice = band.voices[(size_t) v];
                voice.shelves.start (key);
                voice.on = true;
                voice.ownRuns = false;
                voice.amount.snap (full);
                voice.lastGain = pair (full ? 1.0e9 : 0.0);
                band.lastLin[v][0] = band.lastLin[v][1] = 1.0f;
                band.voice = v;
            };
            if (! current.on) startVoice (band.voice, true);
            else if (! other.on && ! (current.shelves.getKey() == key)) startVoice (1 - band.voice, false);
            const float voiceRamp = (float) (n / (0.025 * rate));
            for (int v = 0; v < 2; ++v)
            {
                auto& voice = band.voices[(size_t) v];
                if (! voice.on) continue;
                voice.amount.advance (v == band.voice, voiceRamp);
                if (v != band.voice && voice.amount.now <= 0.0f && voice.amount.before <= 0.0f) voice.on = false;
            }
        }
    }

    //==========================================================================
    /** Length of the next stretch over which a straight line follows the gains well. */
    static int stretch (const Band& band, int at, int n, const float (&from)[2]) noexcept
    {
        for (int len = 32; len > 4; len /= 2)
        {
            const int end = juce::jmin (n, at + len), half = at + (end - at) / 2;
            bool straight = true;
            for (int c = 0; c < 2 && straight; ++c)
            {
                const float a = from[c], z = band.db[c][end - 1], mid = band.db[c][juce::jmax (at, half - 1)];
                straight = std::abs (z - a) < 2.0f && std::abs (mid - 0.5f * (a + z)) < 0.03f;
            }
            if (straight) return end - at;
        }
        return juce::jmin (4, n - at);
    }

    void zeroLatencyPath (int n, int m, float mix0, float mix1, float& keep0, float& keep1, bool starting) noexcept
    {
        const double rate = fs.load (std::memory_order_relaxed);
        const int os = config.os;
        const double toW = juce::MathConstants<double>::twoPi / (rate * os), top = 0.96 * juce::MathConstants<double>::pi;

        // nothing to do: no band, everything audible
        bool idle = os == 1 && ! deltaRuns && everything && ! starting && auditions[(size_t) audition].on && auditions[(size_t) audition].pass
                    && auditions[(size_t) audition].amount.now >= 1.0f && ! auditions[(size_t) (1 - audition)].on;
        for (auto& band : bands) idle = idle && ! band.active;
        if (idle)
        {
            keep0 = keep1 = 1.0f;
            for (int c = 0; c < 2; ++c) std::copy (osAudio[c], osAudio[c] + n, wet[c]);
            return;
        }

        for (int i = 0; i < m; ++i) lanes[i] = pair (osAudio[0][i], osAudio[1][i]);
        if (os > 1 || mix0 < 1.0f || mix1 < 1.0f || deltaRuns) std::copy (lanes, lanes + m, before);
        if (deltaRuns) std::copy (lanes, lanes + m, ownLanes);

        for (size_t b = 0; b < kMaxBands; ++b)
        {
            auto& band = bands[b];
            if (! band.active) continue;
            const auto& s = settings.bands[b];
            float from[2] = { band.db[0][0], band.db[1][0] };
            for (int at = 0; at < n;)
            {
                const int len = stretch (band, at, n, from), end = at + len;
                from[0] = band.db[0][end - 1];
                from[1] = band.db[1][end - 1];

                bool edges = false;
                if (! juce::exactlyEqual (band.low, (double) s.lowHz) || ! juce::exactlyEqual (band.high, (double) s.highHz))
                {
                    const double a = 1.0 - std::exp (-len / (0.012 * rate));
                    RangeFilter::approach (band.low, s.lowHz, a);
                    RangeFilter::approach (band.high, s.highHz, a);
                    edges = true;
                }
                const double lowW = juce::jmin (top, band.low * toW), highW = juce::jmin (top, band.high * toW);

                Vec2* v = lanes + at * os;
                const int count = len * os;
                for (auto& voice : band.voices)
                {
                    if (! voice.on) continue;
                    const float amount = voice.amount.before + (voice.amount.now - voice.amount.before) * (float) end / (float) n;
                    const auto channelsNow = (Channels) voice.shelves.getKey().channels;
                    const bool midSide = channelsNow == Channels::mid || channelsNow == Channels::side;
                    auto filter = [&] (Vec2* x, BandShelves& shelves, double g0, double g1, Vec2& last)
                    {
                        if (channelsNow == Channels::mid || channelsNow == Channels::left) g1 = 0.0;
                        if (channelsNow == Channels::side || channelsNow == Channels::right) g0 = 0.0;
                        const bool moving = edges || ! juce::exactlyEqual (g0, last[0]) || ! juce::exactlyEqual (g1, last[1]);
                        if (midSide) for (int i = 0; i < count; ++i) x[i] = stmb::midSide (x[i]);
                        shelves.process (x, count, pair (g0, g1), lowW, highW, moving);
                        if (midSide) for (int i = 0; i < count; ++i) x[i] = leftRight (x[i]);
                        last = pair (g0, g1);
                    };
                    if (deltaRuns)
                    {
                        if (! std::exchange (voice.ownRuns, true)) { voice.own = voice.shelves; voice.lastOwn = voice.lastGain; }
                        filter (ownLanes + at * os, voice.own, amount * band.ownDb[0][end - 1], amount * band.ownDb[1][end - 1], voice.lastOwn);
                    }
                    filter (v, voice.shelves, amount * from[0], amount * from[1], voice.lastGain);
                }
                at = end;
            }
        }

        if (mix0 < 1.0f || mix1 < 1.0f)
        {
            const double step = (double) (mix1 - mix0) / m;
            double g = mix0;
            for (int i = 0; i < m; ++i) { g += step; lanes[i] = before[i] + g * (lanes[i] - before[i]); }
        }

        if (deltaRuns)
        {
            const double step = (double) (delta.now - delta.before) / m, mixStep = (double) (mix1 - mix0) / m;
            double dl = delta.before, g = mix0;
            for (int i = 0; i < m; ++i)
            {
                dl += step;
                g += mixStep;
                lanes[i] = (1.0 - dl) * lanes[i] + dl * g * (before[i] - ownLanes[i]);
            }
        }

        listen (n, m, keep0, keep1, starting);
        if (deltaRuns) { keep0 *= 1.0f - delta.before; keep1 *= 1.0f - delta.now; }      // (it has nothing of the plain signal)

        const double dk = (double) (keep1 - keep0) / m;
        double k = keep0;
        if (os > 1) for (int i = 0; i < m; ++i) { k += dk; lanes[i] = lanes[i] - k * before[i]; }
        for (int i = 0; i < m; ++i) { wet[0][i] = (float) lanes[i][0]; wet[1][i] = (float) lanes[i][1]; }
    }

    /** Solo and mute of the Zero Latency path: only the audible ranges go on. */
    void listen (int n, int m, float& keep0, float& keep1, bool starting) noexcept
    {
        const double rate = fs.load (std::memory_order_relaxed);
        const auto& wantedRanges = audible;
        const int order = slopeOrder ((Slope) settings.slope);

        auto start = [&] (int i, bool full)
        {
            auto& a = auditions[(size_t) i];
            a.on = true;
            a.pass = everything;
            a.amount.snap (full);
            if (! everything) a.filter.start (wantedRanges, order, rate * config.os);
            audition = i;
        };
        if (starting) auditions[0].on = auditions[1].on = false;
        if (! auditions[0].on && ! auditions[1].on) start (0, true);
        auto& current = auditions[(size_t) audition];
        const bool same = current.pass == everything && (everything || current.filter.sameShape (wantedRanges, order));
        if (same) { if (! everything) current.filter.setTarget (wantedRanges); }
        else if (! auditions[(size_t) (1 - audition)].on) start (1 - audition, false);

        const float ramp = (float) (n / (0.03 * rate));
        for (int i = 0; i < 2; ++i)
        {
            auto& a = auditions[(size_t) i];
            if (! a.on) continue;
            a.amount.advance (i == audition, ramp);
            if (i != audition && a.amount.before <= 0.0f) a.on = false;
        }
        keep0 = keep1 = 0.0f;
        for (auto& a : auditions) if (a.on && a.pass) { keep0 += a.amount.before; keep1 += a.amount.now; }
        if (keep0 >= 1.0f && keep1 >= 1.0f) return;

        const double glide = 1.0 - std::exp (-n / (0.012 * rate));
        std::fill (heard, heard + m, pair (0.0));
        for (auto& a : auditions)
        {
            if (! a.on) continue;
            if (! a.pass) { a.filter.process (lanes, heard, m, a.amount.before, a.amount.now, glide); continue; }
            const double step = (double) (a.amount.now - a.amount.before) / m;
            double g = a.amount.before;
            for (int i = 0; i < m; ++i) { g += step; heard[i] += g * lanes[i]; }
        }
        std::copy (heard, heard + m, lanes);
    }

    //==========================================================================
    void linearPath (int n, int m, float mix0, float mix1, float& keep0, float& keep1, bool starting) noexcept
    {
        const double rate = fs.load (std::memory_order_relaxed);
        const int os = config.os;
        splitter.setSpec (spec);
        if (offline.load (std::memory_order_relaxed)) splitter.designNow();

        bool any = false;
        const float ramp = (float) (n / (0.03 * rate));
        for (size_t b = 0; b < kMaxBands; ++b)
        {
            const auto& s = settings.bands[b];
            const bool solo = s.used && s.solo, mute = s.used && s.mute;
            any = any || solo;
            if (starting) { bands[b].solo.snap (solo); bands[b].mute.snap (mute); }
            else { bands[b].solo.advance (solo, ramp); bands[b].mute.advance (mute, ramp); }
        }
        if (starting) anySolo.snap (any); else anySolo.advance (any, ramp);
        keep0 = (1.0f - anySolo.before) * (1.0f - delta.before);
        keep1 = (1.0f - anySolo.now) * (1.0f - delta.now);

        // ---- linear gains at the high rate, one set per voice
        for (auto& band : bands)
        {
            band.voiceOn[0] = band.voiceOn[1] = false;
            if (! band.active) continue;
            for (int v = 0; v < 2; ++v)
            {
                auto& voice = band.voices[(size_t) v];
                if (! voice.on) continue;
                const float da = (voice.amount.now - voice.amount.before) / (float) n;
                bool unity = true;
                auto toLinear = [&] (const float (&from)[2][kSub], float (&to)[2][kSub * kMaxOs], float (&lasts)[2])
                {
                    for (int c = 0; c < 2; ++c)
                    {
                        float a = voice.amount.before, last = lasts[c];
                        float* out = to[c];
                        for (int i = 0; i < n; ++i)
                        {
                            a += da;
                            const float db = a * from[c][i];
                            const float g = juce::exactlyEqual (db, 0.0f) ? 1.0f : st::dsp::fastDbToGain (db);
                            unity = unity && juce::exactlyEqual (g, 1.0f) && juce::exactlyEqual (last, 1.0f);
                            const float step = (g - last) / (float) os;
                            for (int j = 1; j < os; ++j) { last += step; *out++ = last; }
                            *out++ = last = g;
                        }
                        lasts[c] = last;
                    }
                };
                toLinear (band.db, band.lin[v], band.lastLin[v]);
                if (deltaRuns)
                {
                    if (! std::exchange (voice.ownRuns, true))
                        for (int c = 0; c < 2; ++c) band.lastOwnLin[v][c] = st::dsp::fastDbToGain (voice.amount.before * band.ownDb[c][0]);
                    toLinear (band.ownDb, band.ownLin[v], band.lastOwnLin[v]);
                }
                band.voiceOn[v] = ! unity;
            }
        }

        for (auto& w : wet) std::fill (w, w + m, 0.0f);
        for (int at = 0; at < m;)
        {
            LinearSplitter::View now, old;
            const int k = splitter.push (osAudio[0] + at, osAudio[1] + at, m - at, now, old);
            addRegions (now, at, k, m, mix0, mix1, keep0, keep1);
            addRegions (old, at, k, m, mix0, mix1, keep0, keep1);
            splitter.finish();
            at += k;
        }
    }

    /** wet += weight * (audible * (range + mix * (worked range - range)) - keep * range), for every region; with Delta
        audible * mix * (range - range worked without Gain) instead of the audible part. */
    void addRegions (const LinearSplitter::View& view, int at, int n, int m, float mix0, float mix1, float keep0, float keep1) noexcept
    {
        auto along = [at, m] (float a, float b, int i) { return a + (b - a) * (float) (at + i) / (float) m; };
        float l[kSub * kMaxOs], r[kSub * kMaxOs];
        for (int region = 0; region < view.numRegions; ++region)
        {
            const int mask = view.masks[region];
            float solo0 = 0.0f, solo1 = 0.0f, open0 = 1.0f, open1 = 1.0f;
            bool worked = false;
            for (int b = 0; b < kMaxBands; ++b)
            {
                if ((mask >> b & 1) == 0) continue;
                const auto& band = bands[(size_t) b];
                solo0 = juce::jmax (solo0, band.solo.before);  solo1 = juce::jmax (solo1, band.solo.now);
                open0 *= 1.0f - band.mute.before;              open1 *= 1.0f - band.mute.now;
                worked = worked || band.voiceOn[0] || band.voiceOn[1];
            }
            const float heard0 = open0 * (1.0f - anySolo.before * (1.0f - solo0)), heard1 = open1 * (1.0f - anySolo.now * (1.0f - solo1));
            const bool plain = juce::exactlyEqual (heard0, keep0) && juce::exactlyEqual (heard1, keep1);
            if (! worked && plain && ! deltaRuns) continue;

            const float* inL = view.signal (region, 0);
            const float* inR = view.signal (region, 1);
            std::copy (inL, inL + n, l);
            std::copy (inR, inR + n, r);
            if (worked) work (mask, &Band::lin, at, n, l, r);

            float weight = view.from, mx = along (mix0, mix1, 0), hr = along (heard0, heard1, 0), kp = along (keep0, keep1, 0);
            const float dm = (mix1 - mix0) / (float) m, dh = (heard1 - heard0) / (float) m, dk = (keep1 - keep0) / (float) m;
            if (deltaRuns)
            {
                float ownL[kSub * kMaxOs], ownR[kSub * kMaxOs];
                std::copy (inL, inL + n, ownL);
                std::copy (inR, inR + n, ownR);
                if (worked) work (mask, &Band::ownLin, at, n, ownL, ownR);
                float dl = along (delta.before, delta.now, 0);
                const float ddl = (delta.now - delta.before) / (float) m;
                for (int i = 0; i < n; ++i)
                {
                    weight += view.step; mx += dm; hr += dh; kp += dk; dl += ddl;
                    wet[0][at + i] += weight * (hr * ((1.0f - dl) * (inL[i] + mx * (l[i] - inL[i])) + dl * mx * (inL[i] - ownL[i])) - kp * inL[i]);
                    wet[1][at + i] += weight * (hr * ((1.0f - dl) * (inR[i] + mx * (r[i] - inR[i])) + dl * mx * (inR[i] - ownR[i])) - kp * inR[i]);
                }
                continue;
            }
            for (int i = 0; i < n; ++i)
            {
                weight += view.step; mx += dm; hr += dh; kp += dk;
                const float own = hr - kp, changed = hr * mx;
                wet[0][at + i] += weight * (own * inL[i] + changed * (l[i] - inL[i]));
                wet[1][at + i] += weight * (own * inR[i] + changed * (r[i] - inR[i]));
            }
        }
    }

    /** One region through the gains (lin or ownLin) of all bands that reach into it. */
    void work (int mask, float (Band::*gains)[2][2][kSub * kMaxOs], int at, int n, float* l, float* r) const noexcept
    {
        for (int b = 0; b < kMaxBands; ++b)
        {
            if ((mask >> b & 1) == 0) continue;
            const auto& band = bands[(size_t) b];
            for (int v = 0; v < 2; ++v)
            {
                if (! band.voiceOn[v]) continue;
                const float* g0 = (band.*gains)[v][0] + at;
                const float* g1 = (band.*gains)[v][1] + at;
                switch ((Channels) band.voices[(size_t) v].shelves.getKey().channels)
                {
                    case Channels::stereo: for (int i = 0; i < n; ++i) { l[i] *= g0[i]; r[i] *= g1[i]; } break;
                    case Channels::left:   for (int i = 0; i < n; ++i) l[i] *= g0[i]; break;
                    case Channels::right:  for (int i = 0; i < n; ++i) r[i] *= g1[i]; break;
                    case Channels::mid:    for (int i = 0; i < n; ++i) { const float d = 0.5f * (g0[i] - 1.0f) * (l[i] + r[i]); l[i] += d; r[i] += d; } break;
                    case Channels::side:   for (int i = 0; i < n; ++i) { const float d = 0.5f * (g1[i] - 1.0f) * (l[i] - r[i]); l[i] += d; r[i] -= d; } break;
                }
            }
        }
    }

    void downsample (int n) noexcept
    {
        for (int c = 0; c < 2; ++c)
        {
            if (config.os == 4)
            {
                second.down (c, wet[c], osScratch[c] , 2 * n);
                const float last = osScratch[c][2 * n - 1];
                for (int i = 2 * n - 1; i > 0; --i) osScratch[c][i] = osScratch[c][i - 1];
                osScratch[c][0] = between[c];
                between[c] = last;
                first.down (c, osScratch[c], wet[c], n);
            }
            else
            {
                std::copy (wet[c], wet[c] + 2 * n, osAudio[c]);
                first.down (c, osAudio[c], wet[c], n);
            }
        }
    }
};

//==============================================================================
Engine::Engine() : impl (std::make_unique<Impl>()) {}
Engine::~Engine() = default;

void Engine::prepare (double sampleRate, int, int numChannels)
{
    impl->fs.store (sampleRate > 0.0 ? sampleRate : 48000.0);
    impl->channels = juce::jlimit (1, 2, numChannels);
    impl->prepareAll();
}

void Engine::reset() noexcept { if (impl->prepared) impl->resetState(); }

void Engine::setConfiguration (Phase p, int q)
{
    q = juce::jlimit (0, 2, q);
    if (impl->prepared && p == impl->phase && q == impl->quality) return;
    impl->phase = p;
    impl->quality = q;
    if (impl->prepared) impl->prepareAll();
}

Phase Engine::getPhase() const noexcept { return impl->phase; }
int Engine::getQuality() const noexcept { return impl->quality; }
int Engine::latencyFor (Phase p, int q, const EngineSettings& s) const noexcept { return impl->latencyOf (p, q, s); }
int Engine::getLatencySamples() const noexcept { return impl->latency.load(); }
void Engine::setOffline (bool b) noexcept { impl->offline.store (b); }

void Engine::setSettings (const EngineSettings& s) noexcept
{
    if (s == impl->given && impl->prepared) return;       // asked for every block
    impl->given = s;
    auto& t = impl->settings;
    t = s;
    t.slope = juce::jlimit (0, 2, s.slope);
    for (auto& b : t.bands)
    {
        b.lowHz = juce::jlimit (limits::freqMin, limits::freqMax / limits::minWidth, b.lowHz);
        b.highHz = juce::jlimit (b.lowHz * 1.01f, juce::jmax (limits::freqMax, b.lowHz * 1.01f), b.highHz);
        b.gainDb = juce::jlimit (-limits::gainMax, limits::gainMax, b.gainDb);
        b.channels = juce::jlimit (0, 4, b.channels);
    }
    impl->settingsChanged();
    impl->latency.store (impl->latencyOf (impl->phase, impl->quality, t));
}

bool Engine::isBandBusy (int b) const noexcept { return impl->bands[(size_t) b].active; }

void Engine::process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept
{
    if (! impl->prepared || n <= 0 || main.getNumChannels() == 0) return;
    juce::ScopedNoDenormals noDenormals;
    impl->process (main, sidechain, n, meters);
}

} // namespace stmb
