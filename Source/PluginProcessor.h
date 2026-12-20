#pragma once
#include "Params.h"
#include "dsp/Engine.h"

class StMbProcessor : public st::ProcessorBase,
                      private juce::AudioProcessorValueTreeState::Listener,
                      private juce::AsyncUpdater
{
public:
    StMbProcessor();
    ~StMbProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    bool isBusesLayoutSupported (const BusesLayout&) const override;

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    stmb::Engine& getEngine() noexcept { return engine; }
    const stmb::Engine& getEngine() const noexcept { return engine; }

    bool isBandUsed (int b) const noexcept { return refs.bands[(size_t) b].used.getBool(); }
    /** A band / everything as the parameters say now. Any thread. */
    stmb::BandSettings getBandSettings (int b) const noexcept;
    stmb::EngineSettings getEngineSettings() const noexcept;
    stmb::Slope getSlope() const noexcept { return (stmb::Slope) juce::jlimit (0, 2, refs.slope.getInt()); }
    double getSampleRateOrDefault() const noexcept { return getSampleRate() > 0.0 ? getSampleRate() : 48000.0; }

    /** Applies a pending phase / oversampling / lookahead change now (normally done asynchronously on the message thread). */
    void applyPendingChanges();

private:
    stmb::Engine engine;
    struct Refs
    {
        struct Band
        {
            st::params::Ref used, bypass, solo, mute, low, high, mode, threshold, range, ratio, knee, attack, release,
                            autoRelease, lookahead, gain, link, chan, source, scLow, scHigh;
        };
        std::array<Band, stmb::kMaxBands> bands;
        st::params::Ref inGain, outGain, mix, phase, slope, quality, bypass;
        void bind (juce::AudioProcessorValueTreeState&);
    } refs;
    bool prepared = false;

    static juce::StringArray asyncParameters();
    void parameterChanged (const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override { applyPendingChanges(); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StMbProcessor)
};
