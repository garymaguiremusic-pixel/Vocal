#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

/** Every user-facing control. All ranges step by exactly 1.0 (dB, LUFS or %),
    so dragging, typing and the mouse wheel all move in whole units. */
namespace vocal::params
{
struct Spec
{
    const char* id;
    const char* name;
    float min, max, def;
    const char* unit;
};

// Leveler
inline constexpr Spec target        { "target",       "Target",            -40.0f,  0.0f, -18.0f, "LUFS" };
inline constexpr Spec range         { "range",        "Range",               0.0f, 24.0f,  12.0f, "dB" };
inline constexpr Spec speed         { "speed",        "Speed",               0.0f,100.0f,  50.0f, "%" };
inline constexpr Spec preserve      { "preserve",     "Preserve Dynamics",   0.0f,100.0f,  30.0f, "%" };
// Clean-up
inline constexpr Spec breathGain    { "breathGain",   "Breath Gain",       -40.0f,  0.0f, -10.0f, "dB" };
inline constexpr Spec sibilanceGain { "sibilanceGain","Sibilance Gain",    -24.0f,  0.0f,  -4.0f, "dB" };
inline constexpr Spec plosiveAmount { "plosive",      "Plosive Removal",     0.0f,100.0f,  80.0f, "%" };
inline constexpr Spec clickInWords  { "clickWords",   "De-click (Words)",    0.0f,100.0f,  40.0f, "%" };
inline constexpr Spec clickBetween  { "clickGaps",    "De-click (Gaps)",     0.0f,100.0f,  70.0f, "%" };
// Output
inline constexpr Spec outputGain    { "output",       "Output",            -24.0f, 24.0f,   0.0f, "dB" };

inline constexpr const char* deltaListen = "delta";
inline constexpr const char* sidechainOn = "sidechain";

inline constexpr std::array<const Spec*, 10> all {
    &target, &range, &speed, &preserve,
    &breathGain, &sibilanceGain, &plosiveAmount, &clickInWords, &clickBetween,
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
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { sidechainOn, version }, "Sidechain", false));
    return layout;
}
} // namespace vocal::params
