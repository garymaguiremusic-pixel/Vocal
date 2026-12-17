#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "../PluginProcessor.h"
#include "LookAndFeel.h"
#include "StepKnob.h"
#include "RealtimeView.h"
#include "TakeView.h"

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
    /** Knobs that are currently shown (some only apply to one mode). */
    int numKnobs() const;
    void setKnobVisible (int index, bool visible);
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
    bool keyPressed (const juce::KeyPress&) override;

    TakeView& getTakeView() noexcept { return takeView; }
    RealtimeView& getRealtimeView() noexcept { return realtimeView; }

    /** Shows or hides the take editor for the current mode (ARA / real-time). */
    void refreshMode();

    /** Switches the take view between the gain lane and the spectral editor. */
    void selectLane (TakeView::Lane l);

private:
    bool showsTakeView() const { return processor.isARAMode() || takeView.hasPreview(); }

    void timerCallback() override;

    void selectTool (TakeView::Tool t);
    void layoutToolbar();

    VocalAudioProcessor& processor;
    VocalLookAndFeel lookAndFeel;

    TakeView takeView;
    juce::TextButton gainLaneButton { "Gain" }, spectralLaneButton { "Spectral" };
    juce::TextButton drawButton { "Draw" }, lockButton { "Lock" }, resetButton { "Reset" }, fitButton { "Fit" };
    juce::TextButton brushButton { "Brush" }, lassoButton { "Lasso" }, eraseButton { "Erase" };
    juce::TextButton attenuateButton { "Attenuate" }, interpolateButton { "Interpolate" }, afterButton { "After" };
    StepKnob reduceSlider;   // dB for new attenuate selections: 1 dB steps, wheel = 1 step
    juce::Label statusLabel;

    RealtimeView realtimeView;
    juce::TextButton sidechainButton { "Sidechain" }, deltaButton { "Delta" };
    juce::TextButton undoButton { "Undo" }, redoButton { "Redo" }, historyButton { "History" };
    juce::TextButton aButton { "A" }, bButton { "B" }, copyButton { "A>B" };
    void showHistoryMenu();
    void refreshWorkflowButtons();
    juce::AudioProcessorValueTreeState::ButtonAttachment sidechainAttachment, deltaAttachment;

    KnobGroup leveler, cleanup, restore, output;
    juce::Rectangle<int> headerArea, toolbarArea, viewArea;
    bool lastARAMode = false;
    bool lastDelta = false;
    // Without one, setTooltip() on any child shows nothing in a plug-in window.
    juce::TooltipWindow tooltipWindow { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalAudioProcessorEditor)
};
} // namespace vocal
