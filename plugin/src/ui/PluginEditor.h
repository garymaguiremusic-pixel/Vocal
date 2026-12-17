#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "../PluginProcessor.h"
#include "LookAndFeel.h"
#include "StepKnob.h"

namespace vocal
{
/** A labelled knob attached to one parameter. */
class ParamKnob final : public juce::Component
{
public:
    ParamKnob (juce::AudioProcessorValueTreeState& state, const params::Spec& spec);
    void resized() override;

    StepKnob knob;
private:
    juce::Label label;
    juce::AudioProcessorValueTreeState::SliderAttachment attachment;
};

/** A titled group of knobs laid out in a row. */
class KnobGroup final : public juce::Component
{
public:
    KnobGroup (juce::String title, juce::AudioProcessorValueTreeState& state, std::initializer_list<const params::Spec*> specs);
    void paint (juce::Graphics&) override;
    void resized() override;
    int numKnobs() const { return (int) knobs.size(); }
private:
    juce::String title;
    std::vector<std::unique_ptr<ParamKnob>> knobs;
};

class VocalAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                        public juce::AudioProcessorEditorARAExtension,
                                        private juce::Timer
{
public:
    explicit VocalAudioProcessorEditor (VocalAudioProcessor&);
    ~VocalAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    VocalAudioProcessor& processor;
    VocalLookAndFeel lookAndFeel;

    KnobGroup leveler, cleanup, output;
    juce::Rectangle<int> headerArea, viewArea;
    bool lastARAMode = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalAudioProcessorEditor)
};
} // namespace vocal
