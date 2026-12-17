#include "PluginEditor.h"

namespace vocal
{
ParamKnob::ParamKnob (juce::AudioProcessorValueTreeState& state, const params::Spec& spec)
    : attachment (state, spec.id, knob)
{
    label.setText (spec.name, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    label.setColour (juce::Label::textColourId, colours::dimText);
    addAndMakeVisible (label);

    knob.setDoubleClickReturnValue (true, spec.def);
    knob.setTextValueSuffix (juce::String (" ") + spec.unit);
    knob.setNumDecimalPlacesToDisplay (0);
    knob.setTooltip (juce::String (spec.name) + " (mouse wheel: 1 " + spec.unit + " per step, double-click: reset)");
    addAndMakeVisible (knob);
}

void ParamKnob::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (juce::jmax (16, r.getHeight() / 7)));
    knob.setTextBoxStyle (juce::Slider::TextBoxBelow, false, r.getWidth(), juce::jmax (16, r.getHeight() / 7));
    knob.setBounds (r);
}

//==============================================================================
KnobGroup::KnobGroup (juce::String t, juce::AudioProcessorValueTreeState& state, std::initializer_list<const params::Spec*> specs)
    : title (std::move (t))
{
    for (const auto* s : specs)
        addAndMakeVisible (*knobs.emplace_back (std::make_unique<ParamKnob> (state, *s)));
}

void KnobGroup::paint (juce::Graphics& g)
{
    g.setColour (colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText (title.toUpperCase(), getLocalBounds().reduced (10, 6).removeFromTop (16), juce::Justification::left);
}

void KnobGroup::resized()
{
    auto r = getLocalBounds().reduced (8);
    r.removeFromTop (20);
    if (knobs.empty()) return;
    const int w = r.getWidth() / (int) knobs.size();
    for (auto& k : knobs)
        k->setBounds (r.removeFromLeft (w).reduced (4, 0));
}

//==============================================================================
VocalAudioProcessorEditor::VocalAudioProcessorEditor (VocalAudioProcessor& p)
    : AudioProcessorEditor (&p),
      AudioProcessorEditorARAExtension (&p),
      processor (p),
      leveler ("Leveler", p.parameters, { &params::target, &params::range, &params::speed, &params::preserve }),
      cleanup ("Clean-up", p.parameters, { &params::breathGain, &params::sibilanceGain, &params::plosiveAmount,
                                           &params::clickInWords, &params::clickBetween }),
      output ("Output", p.parameters, { &params::outputGain })
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (leveler);
    addAndMakeVisible (cleanup);
    addAndMakeVisible (output);

    setResizable (true, true);
    setResizeLimits (800, 500, 3840, 2160);
    setSize (p.editorWidth, p.editorHeight);

    lastARAMode = p.isARAMode();
    startTimerHz (4);
}

VocalAudioProcessorEditor::~VocalAudioProcessorEditor()
{
    setLookAndFeel (nullptr);
}

void VocalAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);

    auto h = headerArea.reduced (14, 0);
    g.setColour (colours::text);
    g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    g.drawText (JucePlugin_Name, h, juce::Justification::centredLeft);

    const bool ara = processor.isARAMode();
    g.setFont (juce::FontOptions (13.0f));
    g.setColour (ara ? colours::accent : colours::warning);
    g.drawText (ara ? "ARA MODE - whole-take analysis" : "REAL-TIME MODE", h, juce::Justification::centred);
    g.setColour (colours::dimText);
    g.drawText ("v" VOCAL_VERSION_STRING, h, juce::Justification::centredRight);

    // Waveform / spectrogram view area (filled in by M3/M5).
    g.setColour (colours::panel);
    g.fillRoundedRectangle (viewArea.toFloat(), 6.0f);
    g.setColour (colours::dimText);
    g.drawText (ara ? "Take view: analysis and gain curve appear here"
                    : "Real-time mode: insert on a vocal track. Use ARA for the editor view.",
                viewArea, juce::Justification::centred);
}

void VocalAudioProcessorEditor::resized()
{
    auto r = getLocalBounds();
    headerArea = r.removeFromTop (44);
    r.reduce (10, 0);
    r.removeFromBottom (10);

    auto knobs = r.removeFromBottom (juce::jlimit (150, 260, getHeight() / 3));
    r.removeFromBottom (10);
    viewArea = r;

    const int total = leveler.numKnobs() + cleanup.numKnobs() + output.numKnobs();
    const int unit = (knobs.getWidth() - 20) / total;
    leveler.setBounds (knobs.removeFromLeft (unit * leveler.numKnobs()));
    knobs.removeFromLeft (10);
    cleanup.setBounds (knobs.removeFromLeft (unit * cleanup.numKnobs()));
    knobs.removeFromLeft (10);
    output.setBounds (knobs);

    processor.editorWidth = getWidth();
    processor.editorHeight = getHeight();
}

void VocalAudioProcessorEditor::timerCallback()
{
    if (processor.isARAMode() != lastARAMode)
    {
        lastARAMode = processor.isARAMode();
        repaint();
    }
}
} // namespace vocal
