#pragma once
#include "Engine.h"
#include <mutex>

namespace stmb
{

/** Splits a stereo signal into the ranges the bands cover, with exactly linear phase, for the Linear Phase mode.

    All edges of all bands cut the spectrum into regions; each covered region gets one FIR: step(its low edge) -
    step(its high edge). So the regions always add up to the original exactly, joined bands are flat through their edge,
    and bands that overlap simply share a region (their gains multiply there) instead of cancelling each other.

    FFT convolution in equal partitions: the two input spectra are shared by every region. The FIRs are zero in their first
    partition (being windowed), so an output partition depends only on input that is complete when it begins: the
    partitions cost no latency. All but the newest input is known one partition earlier; that part of the work is spread
    evenly over the time in between. The FIRs are designed on a worker thread, handed over through a lock-free triple buffer
    (the audio thread only swaps an index) and cross-faded over one partition. Latency: half the FIR. */
class LinearSplitter : private juce::Thread
{
public:
    static constexpr int kMaxRegions = 2 * kMaxBands - 1;

    /** What the FIRs depend on. */
    struct Spec
    {
        std::array<float, kMaxBands> low {}, high {};
        int usedMask = 0, slope = 1;
        bool operator== (const Spec& o) const noexcept
        {
            if (usedMask != o.usedMask || slope != o.slope) return false;
            for (size_t b = 0; b < kMaxBands; ++b)
                if ((usedMask >> b & 1) != 0 && (! juce::exactlyEqual (low[b], o.low[b]) || ! juce::exactlyEqual (high[b], o.high[b]))) return false;
            return true;
        }
        static Spec from (const EngineSettings&) noexcept;
    };

    LinearSplitter() : juce::Thread ("ST MB linear phase") {}
    ~LinearSplitter() override { release(); }

    /** Message thread, audio stopped. Designs the first FIRs before it returns and starts the worker. */
    void prepare (int firLength, int partition, double sampleRate, const Spec&);
    void release();
    void reset() noexcept;

    /** Audio thread: asks for new FIRs (cheap; the worker looks every few ms). */
    void setSpec (const Spec&) noexcept;
    /** Offline rendering only (locks, may allocate): designs what was asked for before it returns. */
    void designNow();

    //==========================================================================
    struct View
    {
        int numRegions = 0;
        const int* masks = nullptr;                                             // bands that cover each region
        const float* signal (int region, int channel) const noexcept { return data + (size_t) ((region * 2 + channel) * size) + offset; }
        float from = 1.0f, step = 0.0f;                                         // its weight: from + step * (i + 1)
        const float* data = nullptr;
        int size = 0, offset = 0;
    };
    /** Takes up to n samples in and shows the region signals for them (delayed by the latency): `now`, and `old` while a
        cross-fade runs (numRegions 0 otherwise). Returns how many samples were taken. Call finish() after using the views. */
    int push (const float* left, const float* right, int n, View& now, View& old) noexcept;
    void finish() noexcept;

private:
    int L = 0, P = 0, parts = 0, fftSize = 0;                                   // a spectrum: fftSize floats, see st::dsp::RealFft
    double fs = 48000.0;

    struct Slot
    {
        int numRegions = 0;
        std::array<int, kMaxRegions> masks {}, firstPart {}, lastPart {};
        std::vector<float> spectra;                                             // [region][part], grown by the worker
    };
    std::array<Slot, 4> slots;
    static constexpr int kFresh = 4;
    std::atomic<int> shared { 2 };
    int writerSlot = 3, activeSlot = 0, previousSlot = 1;

    // ---- audio
    std::unique_ptr<st::dsp::RealFft> fftAudio;
    std::array<std::vector<float>, 2> input;                                    // the last 2 P samples
    std::array<std::vector<float>, 2> history;                                   // spectra of the last `parts` partitions
    struct Block                                                                // the region signals of one partition
    {
        std::vector<float> now, old;
        std::array<int, kMaxRegions> masksNow {}, masksOld {};
        int regionsNow = 0, regionsOld = 0;                                     // regionsOld > 0: cross-fades from old to now
        bool fading = false;
    };
    std::array<Block, 2> blocks;
    int shown = 0;                                                              // the block that is heard; the other one is in the making
    int jobs = 0, jobsDone = 0;                                                 // one job: one channel of one region
    std::vector<float> work, sums;                                              // sums: one spectrum per job
    int head = 0, fill = 0;
    void transform() noexcept;
    void startBlock() noexcept;
    void runJobs (int upTo) noexcept;
    void finishJobs() noexcept;
    struct Job { const Slot* slot; int region, channel; float* out; };
    Job jobAt (Block&, int index) noexcept;
    void addPartitions (const Job&, int from, float* sum) noexcept;

    // ---- audio -> worker: the wanted spec behind a sequence counter
    Spec lastSent;
    bool sent = false;
    std::atomic<juce::uint32> sequence { 0 };
    std::array<std::atomic<float>, kMaxBands> sharedLow {}, sharedHigh {};
    std::atomic<int> sharedMask { 0 }, sharedSlope { 1 };
    bool readSpec (Spec&) const noexcept;

    // ---- worker
    std::mutex designLock;                                                      // worker against designNow(), never the audio thread
    std::unique_ptr<juce::dsp::FFT> fftDesign;
    std::unique_ptr<st::dsp::RealFft> fftPart;
    std::vector<float> window, designWork, partWork;
    struct Step { float hz = -1.0f; int slope = -1; juce::uint32 age = 0; std::vector<float> fir; };
    std::array<Step, 2 * kMaxBands + 2> steps;                                  // recent edges
    juce::uint32 clock = 0;
    Spec designed;
    void run() override;
    void design (const Spec&);
    const std::vector<float>& stepFor (float hz, int slope);
};

} // namespace stmb
