#include "LinearSplitter.h"

namespace stmb
{

LinearSplitter::Spec LinearSplitter::Spec::from (const EngineSettings& s) noexcept
{
    Spec r;
    r.slope = juce::jlimit (0, 2, s.slope);
    for (int b = 0; b < kMaxBands; ++b)
    {
        const auto& band = s.bands[(size_t) b];
        if (! band.used) continue;
        r.usedMask |= 1 << b;
        r.low[(size_t) b] = band.lowHz;
        r.high[(size_t) b] = juce::jmax (band.highHz, band.lowHz * 1.001f);
    }
    return r;
}

void LinearSplitter::release() { stopThread (4000); }

void LinearSplitter::prepare (int firLength, int partition, double sampleRate, const Spec& spec)
{
    release();
    L = firLength;
    P = partition;
    fs = sampleRate;
    parts = L / P;
    bins = P + 1;
    fftSize = 2 * P;
    fftAudio = std::make_unique<juce::dsp::FFT> (juce::roundToInt (std::log2 (fftSize)));
    fftPart = std::make_unique<juce::dsp::FFT> (juce::roundToInt (std::log2 (fftSize)));
    fftDesign = std::make_unique<juce::dsp::FFT> (juce::roundToInt (std::log2 (2 * L)));
    for (auto& v : input) v.assign ((size_t) fftSize, 0.0f);
    for (auto& v : history) v.assign ((size_t) (parts * bins), Cpx {});
    for (auto& b : blocks)
    {
        b.now.assign ((size_t) (kMaxRegions * 2 * P), 0.0f);
        b.old.assign ((size_t) (kMaxRegions * 2 * P), 0.0f);
        b.regionsNow = b.regionsOld = 0;
        b.fading = false;
    }
    work.assign ((size_t) (2 * fftSize), 0.0f);
    partWork.assign ((size_t) (2 * fftSize), 0.0f);
    designWork.assign ((size_t) (4 * L), 0.0f);
    sum.assign ((size_t) bins, Cpx {});
    for (auto& s : slots) { s.numRegions = 0; s.spectra.clear(); s.spectra.shrink_to_fit(); }
    for (auto& s : steps) { s = Step {}; s.fir.assign ((size_t) L, 0.0f); }

    // Flat in the middle, a cosine taper over the outer half (an edge at 30 Hz keeps its shape within about 0.2 dB at
    // 24 dB/oct); zero in the first and the last partition.
    window.resize ((size_t) L);
    for (int i = 0; i < L; ++i)
    {
        const double x = std::abs ((double) (i - L / 2)) / (L / 2 - P);
        window[(size_t) i] = (float) (x < 0.5 ? 1.0 : x >= 1.0 ? 0.0 : 0.5 + 0.5 * std::cos (juce::MathConstants<double>::twoPi * (x - 0.5)));
    }

    shared.store (2);
    writerSlot = 3; activeSlot = 0; previousSlot = 1;
    sent = false;
    setSpec (spec);
    design (spec);
    startBlock();
    for (int i = 0; i < 3; ++i) { runJobs (jobs); transform(); }       // picks the FIRs up and finishes the fade into them
    reset();
    startThread (juce::Thread::Priority::normal);
}

void LinearSplitter::reset() noexcept
{
    for (auto& v : input) std::fill (v.begin(), v.end(), 0.0f);
    for (auto& v : history) std::fill (v.begin(), v.end(), Cpx {});
    for (auto& b : blocks)
    {
        std::fill (b.now.begin(), b.now.end(), 0.0f);
        std::fill (b.old.begin(), b.old.end(), 0.0f);
    }
    fill = 0;
    jobsDone = 0;
}

//==============================================================================
void LinearSplitter::setSpec (const Spec& s) noexcept
{
    if (sent && s == lastSent) return;
    lastSent = s;
    sent = true;
    sequence.fetch_add (1, std::memory_order_acq_rel);      // odd: being written
    std::atomic_thread_fence (std::memory_order_release);
    for (size_t b = 0; b < kMaxBands; ++b)
    {
        sharedLow[b].store (s.low[b], std::memory_order_relaxed);
        sharedHigh[b].store (s.high[b], std::memory_order_relaxed);
    }
    sharedMask.store (s.usedMask, std::memory_order_relaxed);
    sharedSlope.store (s.slope, std::memory_order_relaxed);
    sequence.fetch_add (1, std::memory_order_release);
}

bool LinearSplitter::readSpec (Spec& s) const noexcept
{
    const auto before = sequence.load (std::memory_order_acquire);
    if ((before & 1) != 0) return false;
    for (size_t b = 0; b < kMaxBands; ++b)
    {
        s.low[b] = sharedLow[b].load (std::memory_order_relaxed);
        s.high[b] = sharedHigh[b].load (std::memory_order_relaxed);
    }
    s.usedMask = sharedMask.load (std::memory_order_relaxed);
    s.slope = sharedSlope.load (std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_acquire);
    return sequence.load (std::memory_order_relaxed) == before;
}

void LinearSplitter::run()
{
    juce::uint32 seen = ~0u;
    while (! threadShouldExit())
    {
        const auto now = sequence.load (std::memory_order_acquire);
        Spec s;
        if (now != seen && readSpec (s))
        {
            seen = now;
            const std::lock_guard<std::mutex> guard (designLock);
            if (! (s == designed)) design (s);
        }
        wait (6);
    }
}

void LinearSplitter::designNow()
{
    const std::lock_guard<std::mutex> guard (designLock);
    if (! (lastSent == designed)) design (lastSent);
}

const std::vector<float>& LinearSplitter::stepFor (float hz, int slope)
{
    Step* oldest = &steps[0];
    ++clock;
    for (auto& s : steps)
    {
        if (s.slope == slope && juce::exactlyEqual (s.hz, hz)) { s.age = clock; return s.fir; }
        if (s.age < oldest->age) oldest = &s;
    }
    auto& s = *oldest;
    s.hz = hz; s.slope = slope; s.age = clock;

    // zero-phase spectrum of the step (the same shape as bandWeight) -> its impulse response, centred at L / 2
    const int N = 2 * L;
    std::fill (designWork.begin(), designWork.end(), 0.0f);
    for (int k = 0; k <= N / 2; ++k)
        designWork[(size_t) (2 * k)] = bandWeight ((float) (k * fs / N), hz, limits::freqMax, (Slope) slope);
    for (int k = 1; k < N / 2; ++k) designWork[(size_t) (2 * (N - k))] = designWork[(size_t) (2 * k)];
    fftDesign->performRealOnlyInverseTransform (designWork.data());
    for (int i = 0; i < L; ++i) s.fir[(size_t) i] = designWork[(size_t) ((i - L / 2 + N) % N)] * window[(size_t) i];
    return s.fir;
}

void LinearSplitter::design (const Spec& spec)
{
    designed = spec;

    // ---- edges, sorted; 0 = open below, huge = open above
    constexpr float openAbove = 1.0e9f;
    std::array<float, 2 * kMaxBands> edges {};
    int numEdges = 0;
    auto lowOf = [&] (int b) { const float f = spec.low[(size_t) b]; return isOpenLow (f) ? 0.0f : f; };
    auto highOf = [&] (int b) { const float f = spec.high[(size_t) b]; return isOpenHigh (f) ? openAbove : f; };
    for (int b = 0; b < kMaxBands; ++b)
        if ((spec.usedMask >> b & 1) != 0) { edges[(size_t) numEdges++] = lowOf (b); edges[(size_t) numEdges++] = highOf (b); }
    std::sort (edges.begin(), edges.begin() + numEdges);
    numEdges = (int) (std::unique (edges.begin(), edges.begin() + numEdges, [] (float a, float b) { return b <= a * 1.0005f; }) - edges.begin());

    auto& slot = slots[(size_t) writerSlot];
    slot.numRegions = 0;
    std::vector<std::pair<float, float>> regions;
    for (int e = 0; e + 1 < numEdges; ++e)
    {
        int mask = 0;
        const float lo = edges[(size_t) e], hi = edges[(size_t) e + 1], middle = lo <= 0.0f ? 0.5f * hi : std::sqrt (lo * hi);
        for (int b = 0; b < kMaxBands; ++b)
            if ((spec.usedMask >> b & 1) != 0 && lowOf (b) <= middle && highOf (b) >= middle) mask |= 1 << b;
        if (mask == 0) continue;
        slot.masks[(size_t) slot.numRegions++] = mask;
        regions.push_back ({ lo, hi });
    }
    const size_t needed = (size_t) (slot.numRegions * parts * bins);
    if (slot.spectra.size() < needed) slot.spectra.resize (needed);       // this slot belongs to the worker right now

    // ---- a FIR per region, cut into partitions; silent partitions (high edges ring only briefly) are skipped
    std::vector<float> fir ((size_t) L);
    for (int r = 0; r < slot.numRegions; ++r)
    {
        const auto [lo, hi] = regions[(size_t) r];
        std::fill (fir.begin(), fir.end(), 0.0f);
        if (lo <= 0.0f) fir[(size_t) (L / 2)] = 1.0f;          // open below: everything, minus what is above the high edge
        else { const auto& s = stepFor (lo, spec.slope); std::copy (s.begin(), s.end(), fir.begin()); }
        if (hi < openAbove) { const auto& s = stepFor (hi, spec.slope); for (int i = 0; i < L; ++i) fir[(size_t) i] -= s[(size_t) i]; }

        int first = parts, last = -1;
        for (int p = 1; p < parts; ++p)
        {
            const float* h = fir.data() + p * P;
            float peak = 0.0f;
            for (int i = 0; i < P; ++i) peak = juce::jmax (peak, std::abs (h[i]));
            if (peak < 2.0e-9f) continue;
            first = juce::jmin (first, p);
            last = p;
        }
        slot.firstPart[(size_t) r] = first;
        slot.lastPart[(size_t) r] = last;
        for (int p = first; p <= last; ++p)
        {
            std::fill (partWork.begin(), partWork.end(), 0.0f);
            std::copy (fir.data() + p * P, fir.data() + (p + 1) * P, partWork.begin());
            fftPart->performRealOnlyForwardTransform (partWork.data(), true);
            auto* d = slot.spectra.data() + (size_t) ((r * parts + p) * bins);
            for (int b = 0; b < bins; ++b) d[b] = { partWork[(size_t) (2 * b)], partWork[(size_t) (2 * b + 1)] };
        }
    }
    writerSlot = shared.exchange (writerSlot | kFresh, std::memory_order_acq_rel) & 3;
}

//==============================================================================
int LinearSplitter::push (const float* left, const float* right, int n, View& now, View& old) noexcept
{
    const int k = juce::jmin (n, P - fill);
    std::copy (left, left + k, input[0].data() + P + fill);
    std::copy (right, right + k, input[1].data() + P + fill);
    const float step = 1.0f / (float) P;
    const auto& b = blocks[(size_t) shown];
    now.numRegions = b.regionsNow;                  now.masks = b.masksNow.data();  now.data = b.now.data();  now.size = P;  now.offset = fill;
    old.numRegions = b.fading ? b.regionsOld : 0;   old.masks = b.masksOld.data();  old.data = b.old.data();  old.size = P;  old.offset = fill;
    now.from = b.fading ? (float) fill * step : 1.0f;        now.step = b.fading ? step : 0.0f;
    old.from = 1.0f - (float) fill * step;                   old.step = -step;
    fill += k;
    return k;
}

void LinearSplitter::finish() noexcept
{
    runJobs ((int) (((juce::int64) jobs * fill + P - 1) / P));
    if (fill == P) { transform(); fill = 0; }
}

/** A partition is full: its spectra join the history, the block in the making is shown and the next one begins. */
void LinearSplitter::transform() noexcept
{
    shown = 1 - shown;
    head = (head + 1) % parts;
    for (size_t c = 0; c < 2; ++c)
    {
        std::copy (input[c].begin(), input[c].end(), work.begin());
        std::fill (work.begin() + fftSize, work.end(), 0.0f);
        fftAudio->performRealOnlyForwardTransform (work.data(), true);
        auto* d = history[c].data() + (size_t) (head * bins);
        for (int b = 0; b < bins; ++b) d[b] = { work[(size_t) (2 * b)], work[(size_t) (2 * b + 1)] };
        std::copy (input[c].begin() + P, input[c].end(), input[c].begin());
    }
    startBlock();
}

void LinearSplitter::startBlock() noexcept
{
    auto& b = blocks[(size_t) (1 - shown)];
    b.fading = false;
    if ((shared.load (std::memory_order_acquire) & kFresh) != 0)
    {
        const int fresh = shared.exchange (previousSlot, std::memory_order_acq_rel) & 3;
        previousSlot = activeSlot;
        activeSlot = fresh;
        b.fading = true;
        b.regionsOld = slots[(size_t) previousSlot].numRegions;
        b.masksOld = slots[(size_t) previousSlot].masks;
    }
    b.regionsNow = slots[(size_t) activeSlot].numRegions;
    b.masksNow = slots[(size_t) activeSlot].masks;
    jobs = 2 * (b.regionsNow + (b.fading ? b.regionsOld : 0));
    jobsDone = 0;
}

void LinearSplitter::runJobs (int upTo) noexcept
{
    auto& b = blocks[(size_t) (1 - shown)];
    for (; jobsDone < upTo; ++jobsDone)
    {
        const bool isOld = jobsDone >= 2 * b.regionsNow;
        const int j = isOld ? jobsDone - 2 * b.regionsNow : jobsDone;
        convolve (slots[(size_t) (isOld ? previousSlot : activeSlot)], j / 2, j % 2, (isOld ? b.old : b.now).data() + j * P);
    }
}

void LinearSplitter::convolve (const Slot& slot, int r, int c, float* out) noexcept
{
    // `head` is the partition before the one this output belongs to, hence p - 1
    std::fill (sum.begin(), sum.end(), Cpx {});
    auto* __restrict y = reinterpret_cast<float*> (sum.data());
    for (int p = slot.firstPart[(size_t) r]; p <= slot.lastPart[(size_t) r]; ++p)
    {
        const auto* h = reinterpret_cast<const float*> (slot.spectra.data() + (size_t) ((r * parts + p) * bins));
        const auto* x = reinterpret_cast<const float*> (history[(size_t) c].data() + (size_t) (((head - (p - 1) + parts) % parts) * bins));
        for (int b = 0; b < bins; ++b)
        {
            const float xr = x[2 * b], xi = x[2 * b + 1], hr = h[2 * b], hi = h[2 * b + 1];
            y[2 * b]     += xr * hr - xi * hi;
            y[2 * b + 1] += xr * hi + xi * hr;
        }
    }
    std::copy (y, y + 2 * bins, work.begin());
    for (int b = 1; b < P; ++b)
    {
        work[(size_t) (2 * (fftSize - b))] = y[2 * b];
        work[(size_t) (2 * (fftSize - b) + 1)] = -y[2 * b + 1];
    }
    fftAudio->performRealOnlyInverseTransform (work.data());
    std::copy (work.begin() + P, work.begin() + fftSize, out);
}

} // namespace stmb
