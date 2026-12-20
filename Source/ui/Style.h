#pragma once
#include "../Params.h"

namespace stmb::style
{

/** ST MB's identity: the family's near-black graphite in the silk style. Controls take the colour of the band they belong
    to (stmb::bandColour); white is kept for values and their marks, warm white (Theme::accent) for what belongs to no band.
    Called once from the processor constructor. */
void applyTheme();

/** The whole window behind everything: neutral graphite, lighter at the top, with the header and footer strips. */
void paintBackdrop (juce::Graphics&, juce::Rectangle<float> window, float headerHeight, float footerHeight);

/** Face of a knob on glass: dark, with a thin outline that is open at the bottom. `lift` lightens it (hover, drag). */
void paintKnobFace (juce::Graphics&, juce::Point<float> centre, float radius, float lift = 0.0f);

/** Knob travel: -140..+140 degrees from 12 o'clock. */
constexpr float knobTravel = 140.0f * juce::MathConstants<float>::pi / 180.0f;
inline float knobAngle (float normalised) { return knobTravel * (2.0f * normalised - 1.0f); }
/** An arc with round ends (angles from 12 o'clock); a dot when both ends meet. */
void strokeArc (juce::Graphics&, juce::Point<float> centre, float radius, float from, float to, float width);
/** A short radial mark with round ends. */
void addRadial (juce::Path&, juce::Point<float> centre, float angle, float r0, float r1);

/** Writes one line centred on x, standing on `baseline`. */
void textOn (juce::Graphics&, const juce::String&, const juce::Font&, float centreX, float baseline);

/** The same from x to the right. */
void textAt (juce::Graphics&, const juce::String&, const juce::Font&, float x, float baseline);

/** A softly lifted tab on the glass. `lit` (0..1) turns it on in `tint`, `hover` (0..1) lightens it. */
void paintTab (juce::Graphics&, juce::Rectangle<float>, juce::Colour tint, float lit, float hover);

/** The darkest round surface (around the centre dial) and its unlit ticks. */
juce::Colour dialWell();
juce::Colour dialTick();

} // namespace stmb::style
