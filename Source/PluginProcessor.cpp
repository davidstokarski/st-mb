#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "FactoryPresets.h"
#include "ui/Strip.h"
#include "ui/Style.h"

using namespace stmb;

namespace
{
    constexpr int kChunk = 64;                 // parameter update granularity (samples)
    constexpr int kPendingChangeHz = 30;       // how often a change that needs the message thread is looked for
    constexpr float kLoudest = 1.0e6f;         // +120 dBFS: whatever is beyond is not sound

    /** A broken session can hold "nan"; the engine must never see it. */
    float value (const st::params::Ref& r) noexcept
    {
        const float v = r.get();
        return std::isfinite (v) ? v : r.param->convertFrom0to1 (r.param->getDefaultValue());
    }
    int choice (const st::params::Ref& r, int last) noexcept { return juce::jlimit (0, last, (int) std::lround (value (r))); }

    /** Silences NaN, infinity and absurd levels (one such sample would stay in the filters for ever). True if it found any. */
    bool silenceBroken (float* d, int n) noexcept
    {
        int broken = 0;
        for (int i = 0; i < n; ++i) broken |= (int) ! (std::abs (d[i]) <= kLoudest);
        if (broken == 0) return false;
        bool found = false;
        for (int i = 0; i < n; ++i)
            if (! (std::abs (d[i]) <= kLoudest)) { d[i] = 0.0f; found = true; }
        return found;
    }

    /** An edge pair the engine can work with, whatever automation or a session made of it: both inside the range, at
        least the narrowest band apart. */
    void tidyEdges (float& low, float& high) noexcept
    {
        low = juce::jlimit (limits::freqMin, limits::freqMax / limits::minWidth, low);
        high = juce::jlimit (low * limits::minWidth, limits::freqMax, high);
    }
}

void StMbProcessor::Refs::bind (juce::AudioProcessorValueTreeState& s)
{
    inGain.bind (s, ids::inputGain);   outGain.bind (s, ids::outputGain);
    mix.bind (s, ids::mix);            phase.bind (s, ids::phase);
    slope.bind (s, ids::slope);        quality.bind (s, ids::quality);
    bypass.bind (s, ids::bypass);      delta.bind (s, ids::delta);
    for (int i = 0; i < kMaxBands; ++i)
    {
        auto& b = bands[(size_t) i];
        auto to = [&s, i] (st::params::Ref& r, const char* suffix) { r.bind (s, ids::band (i, suffix)); };
        to (b.used, "used");           to (b.bypass, "bypass");       to (b.solo, "solo");          to (b.mute, "mute");
        to (b.low, "low");             to (b.high, "high");           to (b.mode, "mode");          to (b.threshold, "threshold");
        to (b.range, "range");         to (b.ratio, "ratio");         to (b.knee, "knee");          to (b.attack, "attack");
        to (b.release, "release");     to (b.autoRelease, "auto_release"); to (b.lookahead, "lookahead"); to (b.gain, "gain");
        to (b.link, "link");           to (b.chan, "chan");           to (b.source, "sc_source");   to (b.scLow, "sc_low");
        to (b.scHigh, "sc_high");      to (b.releaseFast, "release_fast");
    }
}

juce::StringArray StMbProcessor::latencyParameters()
{
    juce::StringArray a { ids::phase, ids::slope, ids::quality };
    for (int b = 0; b < kMaxBands; ++b)
        for (auto suffix : { "used", "bypass", "lookahead" }) a.add (ids::band (b, suffix));
    return a;
}

StMbProcessor::StMbProcessor()
    : ProcessorBase (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                      .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                      .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false),
                     createParameterLayout())
{
    refs.bind (apvts);
    registerFactoryPresets (presets);
    stmb::style::applyTheme();
    st::Knob::setDoubleClickEntersValue (true);    // double-click types a value, Cmd-click resets

    // In a new instance the bands link their channels by half. The default is all the way, for sessions from before. Nobody has
    // changed anything by that: it is no undo step, and Init isn't modified.
    for (int b = 0; b < kMaxBands; ++b)
    {
        auto& link = param (ids::band (b, "link"));
        link.setValueNotifyingHost (link.convertTo0to1 (limits::newBandLink));
    }
    apvts.copyState();   // (takes the values into the state now, not with the timer)
    undoManager.clearUndoHistory();
    std::vector<float> fresh;
    for (auto* p : getParameters()) fresh.push_back (p->getValue());
    presets.slotRestored (fresh);
    // listening to what the bands take away, or without them, is no part of the sound: presets and A/B leave both alone
    presets.keepParameters = ab.keepParameters = { ids::bypass, ids::delta };
    for (auto& id : latencyParameters()) apvts.addParameterListener (id, this);
    startTimerHz (kPendingChangeHz);
}

StMbProcessor::~StMbProcessor()
{
    unregisterInstance();   // first: views of this instance (elsewhere) still use its members
    stopTimer();
    for (auto& id : latencyParameters()) apvts.removeParameterListener (id, this);
}

bool StMbProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    if (in != out) return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

//==============================================================================
BandSettings StMbProcessor::getBandSettings (int i) const noexcept
{
    const auto& b = refs.bands[(size_t) i];
    BandSettings s;
    s.used = b.used.getBool();          s.bypass = b.bypass.getBool();
    s.solo = b.solo.getBool();          s.mute = b.mute.getBool();
    s.lowHz = value (b.low);            s.highHz = value (b.high);
    tidyEdges (s.lowHz, s.highHz);
    s.mode = choice (b.mode, 3);
    s.thresholdDb = value (b.threshold); s.rangeDb = value (b.range);
    s.ratio = value (b.ratio);          s.kneeDb = value (b.knee);
    s.attackMs = value (b.attack);      s.releaseMs = value (b.release);
    if (s.releaseMs < limits::releaseMin + 0.005f) s.releaseMs = value (b.releaseFast);
    s.autoRelease = b.autoRelease.getBool();
    s.lookaheadMs = value (b.lookahead); s.gainDb = value (b.gain);
    s.link = value (b.link) * 0.01f;
    s.channels = choice (b.chan, 4);
    s.source = choice (b.source, 3);
    s.scLowHz = value (b.scLow);        s.scHighHz = value (b.scHigh);
    tidyEdges (s.scLowHz, s.scHighHz);
    return s;
}

EngineSettings StMbProcessor::getEngineSettings() const noexcept
{
    EngineSettings s;
    for (int b = 0; b < kMaxBands; ++b) s.bands[(size_t) b] = getBandSettings (b);
    readCommon (s);
    return s;
}

void StMbProcessor::updateSettings() noexcept
{
    for (int b = 0; b < kMaxBands; ++b)
    {
        auto& s = settingsNow.bands[(size_t) b];
        if (isBandUsed (b) || engine.isBandBusy (b)) s = getBandSettings (b);
        else s.used = false;
    }
    readCommon (settingsNow);
}

void StMbProcessor::readCommon (EngineSettings& s) const noexcept
{
    s.inputDb = value (refs.inGain);
    s.outputDb = value (refs.outGain);
    s.mix = value (refs.mix) * 0.01f;
    s.slope = (int) getSlope();
    s.delta = refs.delta.getBool();
    s.bypass = refs.bypass.getBool();
}

stmb::Slope StMbProcessor::getSlope() const noexcept { return (Slope) choice (refs.slope, 2); }
stmb::Phase StMbProcessor::wantedPhase() const noexcept { return (Phase) choice (refs.phase, 1); }
int StMbProcessor::wantedQuality() const noexcept { return choice (refs.quality, 2); }

//==============================================================================
void StMbProcessor::applyPendingChanges()
{
    changePending.store (false);   // first: a change during the work below is seen next time
    if (! prepared.load()) return;

    const auto p = wantedPhase();
    const int q = wantedQuality();
    if (p != engine.getPhase() || q != engine.getQuality())
    {
        // Re-preparing allocates: never on the audio thread, and not while that thread is inside the engine.
        // suspendProcessing waits for the running block (callback lock), so it stays outside our own lock.
        suspendProcessing (true);
        {
            const juce::ScopedLock sl (configLock);
            engine.setConfiguration (p, q);
        }
        suspendProcessing (false);
    }
    setLatencySamples (engine.latencyFor (p, q, getEngineSettings()));
}

void StMbProcessor::prepareToPlay (double sampleRate, int)
{
    prepareShell (sampleRate);
    const auto p = wantedPhase();
    const int q = wantedQuality();
    {
        const juce::ScopedLock sl (configLock);
        engine.setSettings (getEngineSettings());
        engine.prepare (sampleRate, kChunk, juce::jlimit (1, 2, getMainBusNumOutputChannels()));
        if (p != engine.getPhase() || q != engine.getQuality()) engine.setConfiguration (p, q);
        engine.reset();
    }
    resetWanted.store (false);
    prepared.store (true);
    setLatencySamples (engine.latencyFor (p, q, getEngineSettings()));
}

//==============================================================================
void StMbProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)         { process (buffer, false); }
void StMbProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) { process (buffer, true); }

void StMbProcessor::process (juce::AudioBuffer<float>& buffer, bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const int total = buffer.getNumSamples();

    auto main = getBusBuffer (buffer, false, 0);
    for (int c = getMainBusNumInputChannels(); c < main.getNumChannels(); ++c) main.clear (c, 0, total);
    const int channels = juce::jmin (2, main.getNumChannels());
    if (channels == 0 || total == 0 || ! prepared.load()) return;

    // (buffers that refer to the host's channels: no copy, no allocation)
    const bool hasSc = getBusCount (true) > 1 && getChannelCountOfBus (true, 1) > 0;
    auto sc = hasSc ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();

    for (int c = 0; c < channels; ++c) silenceBroken (main.getWritePointer (c), total);
    for (int c = 0; c < juce::jmin (2, sc.getNumChannels()); ++c) silenceBroken (sc.getWritePointer (c), total);

    if (resetWanted.exchange (false)) engine.reset();
    engine.setOffline (isNonRealtime());   // linear phase then waits for its filters instead of following them

    inputMeter.push (main.getArrayOfReadPointers(), channels, total);
    preAnalyzer.push (main.getArrayOfReadPointers(), channels, total);

    for (int start = 0; start < total; start += kChunk)
    {
        const int n = juce::jmin (kChunk, total - start);
        float* ptrs[2] = { main.getWritePointer (0, start), channels > 1 ? main.getWritePointer (1, start) : nullptr };
        juce::AudioBuffer<float> chunk (ptrs, channels, n);
        juce::AudioBuffer<float> scChunk;
        if (hasSc)
        {
            float* sp[2] = { sc.getWritePointer (0, start), sc.getNumChannels() > 1 ? sc.getWritePointer (1, start) : nullptr };
            scChunk.setDataToReferTo (sp, juce::jmin (2, sc.getNumChannels()), n);
        }
        updateSettings();
        settingsNow.bypass = settingsNow.bypass || forceBypass;
        engine.setSettings (settingsNow);
        engine.process (chunk, hasSc ? &scChunk : nullptr, n);

        // should never happen; if it does, a click is better than silence until the next restart
        bool broken = false;
        for (int c = 0; c < channels; ++c) broken = silenceBroken (ptrs[c], n) || broken;
        if (broken) engine.reset();
    }

    outputMeter.push (main.getArrayOfReadPointers(), channels, total);
    postAnalyzer.push (main.getArrayOfReadPointers(), channels, total);
}

//==============================================================================
void StMbProcessor::setStateInformation (const void* data, int size)
{
    ProcessorBase::setStateInformation (data, size);
    repairParameters();
    changePending.store (true);
    // a host that restores a session while running may ask for the latency right away
    if (juce::MessageManager::existsAndIsCurrentThread()) applyPendingChanges();
}

void StMbProcessor::stateRestored()
{
    repairParameters();   // presets, too, are files that can be broken
    applyPendingChanges();
}

void StMbProcessor::prepareState (juce::ValueTree& state, const juce::ValueTree& saved, Origin origin) const
{
    if (origin != Origin::factoryPreset || st::PresetManager::getNameIn (saved) != "Init") return;
    for (int b = 0; b < kMaxBands; ++b)
        if (auto p = state.getChildWithProperty ("id", ids::band (b, "link")); p.isValid()) p.setProperty ("value", limits::newBandLink, nullptr);
}

void StMbProcessor::repairParameters()
{
    for (auto* p : getParameters())
        if (! std::isfinite (p->getValue())) p->setValueNotifyingHost (p->getDefaultValue());
}

//==============================================================================
std::unique_ptr<juce::Component> StMbProcessor::createStripView() { return std::make_unique<stmb::BandStrip> (*this); }
int StMbProcessor::getStripWidth (int height) const { return st::CardView::widthFor (height, 1.15f, 6); }

st::InstanceRegistry::Card StMbProcessor::getCard() const
{
    return { "MB", "M1.5 9C3 9 3 5 5.2 5S7.6 9 9 9S10.8 13.5 13 13.5S15 9 16.5 9M1.5 9H16.5", "multiband compressor dynamics" };
}

juce::AudioProcessorEditor* StMbProcessor::createEditor() { return new StMbEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StMbProcessor(); }
