#pragma once

/*  Every parameter as hosts, sessions and presets know it. Sessions store IDs and plain values, hosts store positions
    between 0 and 1, so an ID, an order of choices or a range that changes breaks people's projects.

    This list only ever grows. If the suite "processor: frozen parameters" fails, the code is wrong, not the list, unless you
    added a parameter: then append the line the suite prints. (Before the first release the list may still be corrected.) */
namespace frozen
{
struct Row
{
    const char* id;
    const char* name;
    float lowest, middle, highest, defaultValue;   // plain values; middle = the value at position 0.5
    const char* choices;                           // "" for a number
};

inline const Row global[] = {
    { "in_gain", "Input Gain", -24.0f, 0.0f, 24.0f, 0.0f, "" },
    { "out_gain", "Output Gain", -24.0f, 0.0f, 24.0f, 0.0f, "" },
    { "mix", "Mix", 0.0f, 50.0f, 100.0f, 100.0f, "" },
    { "phase_mode", "Phase", 0.0f, 0.0f, 1.0f, 0.0f, "Zero Latency|Linear Phase" },
    { "slope", "Slope", 0.0f, 0.0f, 2.0f, 1.0f, "12 dB/oct|24 dB/oct|48 dB/oct" },
    { "oversampling", "Oversampling", 0.0f, 0.0f, 2.0f, 0.0f, "Off|2x|4x" },
    { "bypass", "Bypass", 0.0f, 0.0f, 1.0f, 0.0f, "off|on" },
};

/** Added after 0.1.8, behind all of the above: first `later` for each band 1..8, then `laterGlobal`. */
inline const Row later[] = {
    { "release_fast", "Release Below 5 ms", 0.1f, 0.7071f, 5.0f, 5.0f, "" },
};
inline const Row laterGlobal[] = {
    { "delta", "Delta", 0.0f, 0.0f, 1.0f, 0.0f, "off|on" },
};

/** For each band 1..8: the ID has the prefix "b<n>_", the name "Band <n> ". */
inline const Row band[] = {
    { "used", "Used", 0.0f, 0.0f, 1.0f, 0.0f, "off|on" },
    { "bypass", "Bypass", 0.0f, 0.0f, 1.0f, 0.0f, "off|on" },
    { "solo", "Solo", 0.0f, 0.0f, 1.0f, 0.0f, "off|on" },
    { "mute", "Mute", 0.0f, 0.0f, 1.0f, 0.0f, "off|on" },
    { "low", "Low Frequency", 20.0f, 632.4555f, 20000.0f, 200.0f, "" },
    { "high", "High Frequency", 20.0f, 632.4555f, 20000.0f, 1200.0f, "" },
    { "mode", "Mode", 0.0f, 0.0f, 3.0f, 0.0f, "Compress|Expand|Compress Up|Expand Up" },
    { "threshold", "Threshold", -60.0f, -30.0f, 0.0f, -24.0f, "" },
    { "range", "Range", 0.0f, 18.0f, 36.0f, 12.0f, "" },
    { "ratio", "Ratio", 1.0f, 6.0f, 100.0f, 4.0f, "" },
    { "knee", "Knee", 0.0f, 18.0f, 36.0f, 6.0f, "" },
    { "attack", "Attack", 0.05f, 10.0f, 250.0f, 10.0f, "" },
    { "release", "Release", 5.0f, 150.0f, 2500.0f, 120.0f, "" },
    { "auto_release", "Auto Release", 0.0f, 0.0f, 1.0f, 0.0f, "off|on" },
    { "lookahead", "Lookahead", 0.0f, 10.0f, 20.0f, 0.0f, "" },
    { "gain", "Gain", -24.0f, 0.0f, 24.0f, 0.0f, "" },
    { "link", "Stereo Link", 0.0f, 50.0f, 100.0f, 100.0f, "" },
    { "chan", "Channels", 0.0f, 0.0f, 4.0f, 0.0f, "Stereo|Mid|Side|Left|Right" },
    { "sc_source", "Listens To", 0.0f, 0.0f, 3.0f, 0.0f, "Band|Custom Range|Side Chain|Side Chain, Custom Range" },
    { "sc_low", "Listen Low", 20.0f, 632.4555f, 20000.0f, 200.0f, "" },
    { "sc_high", "Listen High", 20.0f, 632.4555f, 20000.0f, 1200.0f, "" },
};
} // namespace frozen
