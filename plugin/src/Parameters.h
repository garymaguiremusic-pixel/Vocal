#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

/** Every user-facing control. All ranges step by exactly 1.0 (dB, LUFS or %),
    so dragging, typing and the mouse wheel all move in whole units. */
namespace vocal::params
{
struct Spec
{
    const char* id;
    const char* name;      // full name: host automation lists and tooltips
    float min, max, def;
    const char* unit;
    const char* label;     // short on-screen label that fits the smallest window
};

// Leveler
inline constexpr Spec target        { "target",       "Target",            -40.0f,  0.0f, -18.0f, "LUFS", "Target" };
inline constexpr Spec range         { "range",        "Range",               0.0f, 24.0f,  12.0f, "dB", "Range" };
inline constexpr Spec speed         { "speed",        "Speed",               0.0f,100.0f,  50.0f, "%", "Speed" };
inline constexpr Spec preserve      { "preserve",     "Preserve Dynamics",   0.0f,100.0f,  30.0f, "%", "Preserve" };
inline constexpr Spec scOffset      { "scOffset",     "Sidechain Offset",  -12.0f, 12.0f,   0.0f, "dB", "SC Offset" };
// Clean-up
inline constexpr Spec breathGain    { "breathGain",   "Breath Gain",       -40.0f,  0.0f, -10.0f, "dB", "Breath" };
inline constexpr Spec sibilanceGain { "sibilanceGain","Sibilance Gain",    -24.0f,  0.0f,  -4.0f, "dB", "Sibilance" };
inline constexpr Spec plosiveAmount { "plosive",      "Plosive Removal",     0.0f,100.0f,  80.0f, "%", "Plosive" };
inline constexpr Spec clickInWords  { "clickWords",   "De-click (Words)",    0.0f,100.0f,  40.0f, "%", "Word Click" };
inline constexpr Spec clickBetween  { "clickGaps",    "De-click (Gaps)",     0.0f,100.0f,  70.0f, "%", "Gap Click" };
// Restore
inline constexpr Spec dereverb      { "dereverb",     "De-reverb",           0.0f,100.0f,   0.0f, "%", "De-reverb" };
inline constexpr Spec isolation     { "isolation",    "Isolation",           0.0f,100.0f,   0.0f, "%", "Isolate" };

// Output
inline constexpr Spec outputGain    { "output",       "Output",            -24.0f, 24.0f,   0.0f, "dB", "Output" };

inline constexpr const char* deltaListen = "delta";
inline constexpr const char* sidechainOn = "sidechain";

inline constexpr std::array<const Spec*, 13> all {
    &target, &range, &speed, &preserve, &scOffset,
    &breathGain, &sibilanceGain, &plosiveAmount, &clickInWords, &clickBetween,
    &dereverb, &isolation,
    &outputGain };

inline constexpr float kStep = 1.0f;

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    int version = 1;

    for (const auto* s : all)
    {
        auto attrs = juce::AudioParameterFloatAttributes()
                         .withLabel (s->unit)
                         .withStringFromValueFunction ([unit = juce::String (s->unit)] (float v, int)
                                                       { return juce::String (juce::roundToInt (v)) + " " + unit; });
        layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { s->id, version },
                                                                 s->name,
                                                                 juce::NormalisableRange<float> (s->min, s->max, kStep),
                                                                 s->def,
                                                                 attrs));
    }

    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { deltaListen, version }, "Delta Listen", false));
    // Real-time mode: the rider's target follows the sidechain (backing mix) + SC Offset.
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { sidechainOn, version }, "Sidechain", false));
    return layout;
}
} // namespace vocal::params
