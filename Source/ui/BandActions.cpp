#include "BandActions.h"

namespace stmb
{

using namespace limits;

namespace
{
    constexpr float newBandOctaves = 2.0f;
    constexpr float apartOctaves = 0.13f;      // how far pulling apart moves each of the two edges
}

float BandActions::get (int band, const char* suffix) const { return proc.apvts.getRawParameterValue (ids::band (band, suffix))->load(); }

void BandActions::put (int band, const juce::String& suffix, float plainValue)
{
    auto& p = proc.param (ids::band (band, suffix));
    const float v = p.convertTo0to1 (plainValue);
    if (juce::exactlyEqual (v, p.getValue())) return;
    p.beginChangeGesture();
    p.setValueNotifyingHost (v);
    p.endChangeGesture();
}

void BandActions::beginStep (const juce::String& name)
{
    st::ValueEntry::closeAny();
    st::WheelTurn::endAny();
    proc.apvts.copyState();     // writes pending values into the state
    proc.undoManager.beginNewTransaction (name);
}

void BandActions::endStep() { proc.apvts.copyState(); }

void BandActions::setValue (int band, const juce::String& suffix, float plainValue, const juce::String& name)
{
    beginStep (name);
    put (band, suffix, plainValue);
    endStep();
}

//==============================================================================
std::vector<int> BandActions::getOrder() const
{
    std::vector<int> order;
    for (int b = 0; b < kMaxBands; ++b)
        if (proc.isBandUsed (b)) order.push_back (b);
    std::stable_sort (order.begin(), order.end(), [this] (int a, int b)
    {
        const auto x = proc.getBandSettings (a), y = proc.getBandSettings (b);
        return x.lowHz < y.lowHz || (juce::exactlyEqual (x.lowHz, y.lowHz) && x.highHz < y.highHz);
    });
    return order;
}

std::vector<BandActions::Gap> BandActions::getGaps() const
{
    std::vector<Gap> gaps;
    float covered = freqMin;
    for (int b : getOrder())
    {
        const auto s = proc.getBandSettings (b);
        if (s.lowHz > covered && ! sameEdge (s.lowHz, covered)) gaps.push_back ({ covered, s.lowHz });
        covered = juce::jmax (covered, s.highHz);
    }
    if (covered < freqMax && ! sameEdge (covered, freqMax)) gaps.push_back ({ covered, freqMax });
    return gaps;
}

int BandActions::joinedAbove (int band) const
{
    if (! juce::isPositiveAndBelow (band, kMaxBands) || ! proc.isBandUsed (band)) return -1;
    const float edge = proc.getBandSettings (band).highHz;
    if (edge < freqMax)
        for (int b : getOrder())
            if (b != band && sameEdge (proc.getBandSettings (b).lowHz, edge)) return b;
    return -1;
}

int BandActions::joinedBelow (int band) const
{
    if (! juce::isPositiveAndBelow (band, kMaxBands) || ! proc.isBandUsed (band)) return -1;
    const float edge = proc.getBandSettings (band).lowHz;
    if (edge > freqMin)
        for (int b : getOrder())
            if (b != band && sameEdge (proc.getBandSettings (b).highHz, edge)) return b;
    return -1;
}

int BandActions::neighbourAbove (int band) const
{
    const float edge = proc.getBandSettings (band).highHz;
    int best = -1;
    for (int b : getOrder())
    {
        const float lo = proc.getBandSettings (b).lowHz;
        if (b != band && (lo >= edge || sameEdge (lo, edge)) && (best < 0 || lo < proc.getBandSettings (best).lowHz)) best = b;
    }
    return best;
}

int BandActions::neighbourBelow (int band) const
{
    const float edge = proc.getBandSettings (band).lowHz;
    int best = -1;
    for (int b : getOrder())
    {
        const float hi = proc.getBandSettings (b).highHz;
        if (b != band && (hi <= edge || sameEdge (hi, edge)) && (best < 0 || hi > proc.getBandSettings (best).highHz)) best = b;
    }
    return best;
}

//==============================================================================
int BandActions::addBand (float hz)
{
    int slot = 0;
    while (slot < kMaxBands && proc.isBandUsed (slot)) ++slot;
    if (slot == kMaxBands) return -1;

    hz = juce::jlimit (freqMin, freqMax, hz);
    for (const auto& gap : getGaps())
    {
        if (hz < gap.lowHz || hz > gap.highHz || gap.highHz < gap.lowHz * minWidth * 1.001f) continue;
        const float room = std::log2 (gap.highHz / gap.lowHz), width = juce::jmin (newBandOctaves, room);
        const float start = juce::jlimit (0.0f, room - width, std::log2 (hz / gap.lowHz) - 0.5f * width);
        // the gap's own edges stay exact: a band that fills it is joined to its neighbours, or open at the window's ends
        const float lo = start <= 0.0f ? gap.lowHz : gap.lowHz * std::exp2 (start);
        const float hi = start + width >= room - 1.0e-4f ? gap.highHz : lo * std::exp2 (width);

        beginStep ("Add band");
        for (const auto& suffix : ids::bandSuffixes)
        {
            if (suffix == "used") continue;
            auto& p = proc.param (ids::band (slot, suffix));
            const float plain = suffix.endsWith ("low") ? lo : suffix.endsWith ("high") ? hi : suffix == "link" ? newBandLink : p.convertFrom0to1 (p.getDefaultValue());
            put (slot, suffix, plain);
        }
        put (slot, "used", 1.0f);
        endStep();
        return slot;
    }
    return -1;
}

void BandActions::removeBand (int band)
{
    if (! juce::isPositiveAndBelow (band, kMaxBands) || ! proc.isBandUsed (band)) return;
    beginStep ("Remove band");
    put (band, "used", 0.0f);
    put (band, "solo", 0.0f);       // nothing may keep the other bands silent from the dark
    endStep();
}

int BandActions::splitBand (int band, float hz)
{
    if (! juce::isPositiveAndBelow (band, kMaxBands) || ! proc.isBandUsed (band)) return -1;
    int slot = 0;
    while (slot < kMaxBands && proc.isBandUsed (slot)) ++slot;
    const auto s = proc.getBandSettings (band);
    const float first = s.lowHz * minWidth, last = juce::jmin (freqMax, s.highHz) / minWidth;
    if (slot == kMaxBands || first > last || hz <= s.lowHz || hz >= s.highHz) return -1;
    hz = juce::jlimit (first, last, hz);

    beginStep ("Split band");
    for (const auto& suffix : ids::bandSuffixes)
        if (suffix != "used")
            put (slot, suffix, suffix == "low" ? hz : suffix == "high" ? s.highHz : get (band, suffix.toRawUTF8()));
    put (band, "high", hz);
    put (slot, "used", 1.0f);
    endStep();
    return slot;
}

void BandActions::separate (int lowerBand)
{
    const int upperBand = joinedAbove (lowerBand);
    if (upperBand < 0) return;
    const auto lower = proc.getBandSettings (lowerBand), upper = proc.getBandSettings (upperBand);
    // a narrow band gives up less of itself, and never gets narrower than a band may be
    auto give = [] (const BandSettings& s)
    {
        const float width = std::log2 (s.highHz / s.lowHz);
        return juce::jmax (0.0f, juce::jmin (apartOctaves, 0.25f * width, width - std::log2 (minWidth)));
    };
    const float a = give (lower), b = give (upper);
    if (a + b < 2.0e-3f) return;
    beginStep ("Pull bands apart");
    put (lowerBand, "high", lower.highHz * std::exp2 (-a));
    put (upperBand, "low", upper.lowHz * std::exp2 (b));
    endStep();
}

void BandActions::join (int lowerBand)
{
    if (! juce::isPositiveAndBelow (lowerBand, kMaxBands) || ! proc.isBandUsed (lowerBand)) return;
    const int upperBand = neighbourAbove (lowerBand);
    if (upperBand < 0 || joinedAbove (lowerBand) == upperBand) return;
    const float edge = std::sqrt (proc.getBandSettings (lowerBand).highHz * proc.getBandSettings (upperBand).lowHz);
    beginStep ("Join bands");
    put (lowerBand, "high", edge);
    put (upperBand, "low", edge);
    endStep();
}

BandActions::Edge BandActions::getEdge (int band, bool high) const
{
    Edge e;
    (high ? e.lower : e.upper) = band;
    (high ? e.upper : e.lower) = high ? joinedAbove (band) : joinedBelow (band);
    const int under = e.lower >= 0 ? -1 : neighbourBelow (band), over = e.upper >= 0 ? -1 : neighbourAbove (band);
    e.from = e.lower >= 0 ? proc.getBandSettings (e.lower).lowHz * minWidth : under >= 0 ? proc.getBandSettings (under).highHz : freqMin;
    e.to = e.upper >= 0 ? juce::jmin (freqMax, proc.getBandSettings (e.upper).highHz) / minWidth : over >= 0 ? proc.getBandSettings (over).lowHz : freqMax;
    return e;
}

void BandActions::moveEdge (const Edge& e, float hz)
{
    hz = juce::jlimit (e.from, juce::jmax (e.from, e.to), hz);
    beginStep ("Move band edge");
    if (e.lower >= 0) put (e.lower, "high", hz);
    if (e.upper >= 0) put (e.upper, "low", hz);
    endStep();
}

float BandActions::getUsualPlace (const Edge& e) const
{
    if (e.upper < 0) return proc.getBandSettings (e.lower).lowHz * std::exp2 (newBandOctaves);
    const float high = juce::jmin (freqMax, proc.getBandSettings (e.upper).highHz);
    return e.lower < 0 ? high * std::exp2 (-newBandOctaves) : std::sqrt (proc.getBandSettings (e.lower).lowHz * high);
}

void BandActions::setListeningEnd (int band, bool high, float hz)
{
    const auto s = proc.getBandSettings (band);
    setValue (band, high ? "sc_high" : "sc_low", high ? juce::jmax (hz, s.scLowHz * minWidth) : juce::jmin (hz, s.scHighHz / minWidth), "Listening range");
}

void BandActions::listenToOwnRange (int band)
{
    const auto s = proc.getBandSettings (band);
    beginStep ("Listening range");
    put (band, "sc_low", s.lowHz);
    put (band, "sc_high", s.highHz);
    endStep();
}

//==============================================================================
juce::String BandActions::copySettings (int band) const
{
    juce::XmlElement xml ("STMBBand");
    for (const auto& suffix : ids::bandSuffixes)
        if (suffix != "used" && suffix != "low" && suffix != "high")
            xml.setAttribute (suffix, (double) get (band, suffix.toRawUTF8()));
    return xml.toString (juce::XmlElement::TextFormat().singleLine().withoutHeader());
}

bool BandActions::pasteSettings (int band, const juce::String& text)
{
    if (! isSettingsText (text) || ! juce::isPositiveAndBelow (band, kMaxBands) || ! proc.isBandUsed (band)) return false;
    const auto xml = text.trimEnd().endsWith ("/>") ? juce::parseXML (text) : nullptr;     // half a text would still parse
    if (xml == nullptr || ! xml->hasTagName ("STMBBand")) return false;
    beginStep ("Paste band settings");
    for (const auto& suffix : ids::bandSuffixes)
    {
        if (suffix == "used" || suffix == "low" || suffix == "high" || (! xml->hasAttribute (suffix) && suffix != "release_fast")) continue;
        const auto v = (float) xml->getDoubleAttribute (suffix, releaseMin);     // (copied by 0.1.8: no release below 5 ms)
        const auto& range = proc.param (ids::band (band, suffix)).getNormalisableRange();
        if (std::isfinite (v)) put (band, suffix, juce::jlimit (range.start, range.end, v));
    }
    endStep();
    return true;
}

} // namespace stmb
