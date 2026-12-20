#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "FactoryPresets.h"
#include "ui/Style.h"

using namespace stmb;

namespace
{
    constexpr int kChunk = 64;   // parameter update granularity (samples)
}

void StMbProcessor::Refs::bind (juce::AudioProcessorValueTreeState& s)
{
    inGain.bind (s, ids::inputGain);   outGain.bind (s, ids::outputGain);
    mix.bind (s, ids::mix);            phase.bind (s, ids::phase);
    slope.bind (s, ids::slope);        quality.bind (s, ids::quality);
    bypass.bind (s, ids::bypass);
    for (int i = 0; i < kMaxBands; ++i)
    {
        auto& b = bands[(size_t) i];
        auto to = [&s, i] (st::params::Ref& r, const char* suffix) { r.bind (s, ids::band (i, suffix)); };
        to (b.used, "used");           to (b.bypass, "bypass");       to (b.solo, "solo");          to (b.mute, "mute");
        to (b.low, "low");             to (b.high, "high");           to (b.mode, "mode");          to (b.threshold, "threshold");
        to (b.range, "range");         to (b.ratio, "ratio");         to (b.knee, "knee");          to (b.attack, "attack");
        to (b.release, "release");     to (b.autoRelease, "auto_release"); to (b.lookahead, "lookahead"); to (b.gain, "gain");
        to (b.link, "link");           to (b.chan, "chan");           to (b.source, "sc_source");   to (b.scLow, "sc_low");
        to (b.scHigh, "sc_high");
    }
}

juce::StringArray StMbProcessor::asyncParameters()
{
    juce::StringArray a { ids::phase, ids::quality };
    for (int b = 0; b < kMaxBands; ++b)
        for (auto s : { "used", "bypass", "lookahead" }) a.add (ids::band (b, s));   // these change the latency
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
    for (auto& id : asyncParameters()) apvts.addParameterListener (id, this);
}

StMbProcessor::~StMbProcessor()
{
    unregisterInstance();   // first: views of this instance (elsewhere) still use its members
    for (auto& id : asyncParameters()) apvts.removeParameterListener (id, this);
    cancelPendingUpdate();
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

BandSettings StMbProcessor::getBandSettings (int i) const noexcept
{
    const auto& b = refs.bands[(size_t) i];
    BandSettings s;
    s.used = b.used.getBool();          s.bypass = b.bypass.getBool();
    s.solo = b.solo.getBool();          s.mute = b.mute.getBool();
    s.lowHz = b.low.get();              s.highHz = juce::jmax (b.high.get(), s.lowHz * limits::minWidth);
    s.mode = juce::jlimit (0, 3, b.mode.getInt());
    s.thresholdDb = b.threshold.get();  s.rangeDb = b.range.get();
    s.ratio = b.ratio.get();            s.kneeDb = b.knee.get();
    s.attackMs = b.attack.get();        s.releaseMs = b.release.get();
    s.autoRelease = b.autoRelease.getBool();
    s.lookaheadMs = b.lookahead.get();  s.gainDb = b.gain.get();
    s.link = b.link.get() * 0.01f;
    s.channels = juce::jlimit (0, 4, b.chan.getInt());
    s.source = juce::jlimit (0, 3, b.source.getInt());
    s.scLowHz = b.scLow.get();          s.scHighHz = juce::jmax (b.scHigh.get(), s.scLowHz * limits::minWidth);
    return s;
}

EngineSettings StMbProcessor::getEngineSettings() const noexcept
{
    EngineSettings s;
    for (int b = 0; b < kMaxBands; ++b) s.bands[(size_t) b] = getBandSettings (b);
    s.inputDb = refs.inGain.get();
    s.outputDb = refs.outGain.get();
    s.mix = refs.mix.get() * 0.01f;
    s.slope = (int) getSlope();
    s.bypass = refs.bypass.getBool();
    return s;
}

void StMbProcessor::applyPendingChanges()
{
    if (! prepared) return;
    const auto p = (Phase) juce::jlimit (0, 1, refs.phase.getInt());
    const int q = juce::jlimit (0, 2, refs.quality.getInt());
    if (p != engine.getPhase() || q != engine.getQuality())
    {
        suspendProcessing (true);          // re-preparing allocates: never on the audio thread
        engine.setConfiguration (p, q);
        suspendProcessing (false);
    }
    setLatencySamples (engine.latencyFor (p, q, getEngineSettings()));
}

void StMbProcessor::prepareToPlay (double sampleRate, int)
{
    prepareShell (sampleRate);
    engine.setSettings (getEngineSettings());
    engine.prepare (sampleRate, kChunk, juce::jlimit (1, 2, getMainBusNumOutputChannels()));
    engine.setConfiguration ((Phase) juce::jlimit (0, 1, refs.phase.getInt()), juce::jlimit (0, 2, refs.quality.getInt()));
    prepared = true;
    setLatencySamples (engine.latencyFor (engine.getPhase(), engine.getQuality(), getEngineSettings()));
}

void StMbProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int total = buffer.getNumSamples();

    auto main = getBusBuffer (buffer, false, 0);
    for (int c = getMainBusNumInputChannels(); c < main.getNumChannels(); ++c) main.clear (c, 0, total);
    const int channels = juce::jmin (2, main.getNumChannels());
    if (channels == 0) return;

    const bool hasSc = getBusCount (true) > 1 && getChannelCountOfBus (true, 1) > 0;
    auto sc = hasSc ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();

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
        engine.setSettings (getEngineSettings());
        engine.process (chunk, hasSc ? &scChunk : nullptr, n);
    }

    outputMeter.push (main.getArrayOfReadPointers(), channels, total);
    postAnalyzer.push (main.getArrayOfReadPointers(), channels, total);
}

juce::AudioProcessorEditor* StMbProcessor::createEditor() { return new StMbEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StMbProcessor(); }
