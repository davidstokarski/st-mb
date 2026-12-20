#include "BandDisplay.h"

namespace stmb
{
BandDisplay::BandDisplay (StMbProcessor& p) : proc (p), actions (p) {}
void BandDisplay::setSelectedBand (int b) { selected = b; repaint(); }
void BandDisplay::setAnalyzerMode (AnalyzerMode m) { analyzerMode = m; repaint(); }
void BandDisplay::tick (double) {}
void BandDisplay::paintScene (juce::Graphics&) {}
void BandDisplay::paint (juce::Graphics& g) { paintScene (g); }
}
