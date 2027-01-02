#pragma once
#include "Params.h"
#include "dsp/Engine.h"

class StMbProcessor : public st::ProcessorBase,
                      private juce::AudioProcessorValueTreeState::Listener,
                      private juce::Timer
{
public:
    StMbProcessor();
    ~StMbProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    /** Any thread: the engine is cleared at the start of the next block. */
    void reset() override { resetWanted.store (true); }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    /** The host's own bypass button is our Bypass: the dry sound then keeps the latency the host compensates. */
    juce::AudioProcessorParameter* getBypassParameter() const override { return refs.bypass.param; }

    void setStateInformation (const void*, int) override;
    void stateRestored() override;
    void prepareState (juce::ValueTree& state, const juce::ValueTree& saved, Origin) const override;

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    /** ST MB's module in the multiview (st::MultiView). */
    std::unique_ptr<juce::Component> createStripView() override;
    int getStripWidth (int height) const override;
    st::InstanceRegistry::Card getCard() const override;

    stmb::Engine& getEngine() noexcept { return engine; }
    const stmb::Engine& getEngine() const noexcept { return engine; }

    bool isBandUsed (int b) const noexcept { return refs.bands[(size_t) b].used.getBool(); }
    /** A band / everything as the parameters say now. Any thread. */
    stmb::BandSettings getBandSettings (int b) const noexcept;
    stmb::EngineSettings getEngineSettings() const noexcept;
    stmb::Slope getSlope() const noexcept;
    double getSampleRateOrDefault() const noexcept { return getSampleRate() > 0.0 ? getSampleRate() : 48000.0; }

    /** Applies a pending phase / oversampling / latency change now (normally a moment later, by a timer). Message thread. */
    void applyPendingChanges();

private:
    stmb::Engine engine;
    struct Refs
    {
        struct Band
        {
            st::params::Ref used, bypass, solo, mute, low, high, mode, threshold, range, ratio, knee, attack, release,
                            autoRelease, lookahead, gain, link, chan, source, scLow, scHigh, releaseFast;
        };
        std::array<Band, stmb::kMaxBands> bands;
        st::params::Ref inGain, outGain, mix, phase, slope, quality, bypass, delta;
        void bind (juce::AudioProcessorValueTreeState&);
    } refs;
    std::atomic<bool> prepared { false }, changePending { false }, resetWanted { false };
    /** Hosts may call prepareToPlay on another thread than the message thread: only one of them at a time touches the
        engine's memory. Never taken by the audio thread, and never held while the callback lock is wanted. */
    juce::CriticalSection configLock;

    void process (juce::AudioBuffer<float>&, bool forceBypass);
    /** Audio thread: getEngineSettings() without the bands that nobody can hear. */
    stmb::EngineSettings settingsNow;
    void updateSettings() noexcept;
    void readCommon (stmb::EngineSettings&) const noexcept;
    void repairParameters();
    stmb::Phase wantedPhase() const noexcept;
    int wantedQuality() const noexcept;

    static juce::StringArray latencyParameters();
    /** May be the audio thread (automation), where posting a message is not allowed: only leaves a note for the timer. */
    void parameterChanged (const juce::String&, float) override { changePending.store (true); }
    void timerCallback() override { if (changePending.load()) applyPendingChanges(); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StMbProcessor)
};
