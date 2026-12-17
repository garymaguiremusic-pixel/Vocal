#include "PluginEditor.h"

namespace vocal
{
ParamKnob::ParamKnob (juce::AudioProcessorValueTreeState& state, const params::Spec& spec)
    : attachment (state, spec.id, knob)
{
    label.setText (spec.label, juce::dontSendNotification);
    label.setMinimumHorizontalScale (0.8f);
    label.setJustificationType (juce::Justification::centred);
    label.setColour (juce::Label::textColourId, colours::dimText);
    addAndMakeVisible (label);

    knob.setDoubleClickReturnValue (true, spec.def);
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
      takeView (p),
      leveler ("Leveler", p.parameters, { &params::target, &params::range, &params::speed, &params::preserve }),
      cleanup ("Clean-up", p.parameters, { &params::breathGain, &params::sibilanceGain, &params::plosiveAmount,
                                           &params::clickInWords, &params::clickBetween }),
      output ("Output", p.parameters, { &params::outputGain })
{
    setLookAndFeel (&lookAndFeel);

    addAndMakeVisible (takeView);
    for (auto* b : { &drawButton, &lockButton, &resetButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1001);
        b->setColour (juce::TextButton::buttonOnColourId, colours::accent.darker (0.3f));
        b->setColour (juce::TextButton::buttonColourId, colours::panel.brighter (0.08f));
        addAndMakeVisible (*b);
    }
    drawButton.setTooltip ("Draw gain: drag on the take (height = dB)");
    lockButton.setTooltip ("Lock: drag across a span to freeze its current gain");
    resetButton.setTooltip ("Reset: drag across a span to return it to automatic levelling");
    drawButton.onClick  = [this] { selectTool (TakeView::Tool::Draw); };
    lockButton.onClick  = [this] { selectTool (TakeView::Tool::Lock); };
    resetButton.onClick = [this] { selectTool (TakeView::Tool::Reset); };
    drawButton.setToggleState (true, juce::dontSendNotification);

    fitButton.setTooltip ("Zoom to fit (or double-click the take)");
    fitButton.onClick = [this] { takeView.zoomToFit(); };
    fitButton.setColour (juce::TextButton::buttonColourId, colours::panel.brighter (0.08f));
    addAndMakeVisible (fitButton);

    statusLabel.setColour (juce::Label::textColourId, colours::dimText);
    statusLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (statusLabel);
    takeView.onStatusChanged = [this] { statusLabel.setText (takeView.getStatusText(), juce::dontSendNotification); };

    addAndMakeVisible (leveler);
    addAndMakeVisible (cleanup);
    addAndMakeVisible (output);

    setResizable (true, true);
    setResizeLimits (800, 500, 3840, 2160);
    setSize (p.editorWidth, p.editorHeight);

    lastARAMode = ! p.isARAMode();   // forces the first timer tick to lay out visibility
    timerCallback();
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

    const bool ara = showsTakeView();
    g.setFont (juce::FontOptions (13.0f));
    g.setColour (ara ? colours::accent : colours::warning);
    g.drawText (ara ? "ARA MODE - whole-take analysis" : "REAL-TIME MODE", h, juce::Justification::centred);
    g.setColour (colours::dimText);
    g.drawText ("v" VOCAL_VERSION_STRING, h, juce::Justification::centredRight);

    if (! ara)
    {
        g.setColour (colours::panel);
        g.fillRoundedRectangle (viewArea.toFloat(), 6.0f);
        g.setColour (colours::dimText);
        g.drawText ("Real-time mode: insert on a vocal track. Open the plug-in through ARA for the take editor.",
                    viewArea, juce::Justification::centred);
    }
}

void VocalAudioProcessorEditor::selectTool (TakeView::Tool t)
{
    takeView.setTool (t);
}

void VocalAudioProcessorEditor::resized()
{
    auto r = getLocalBounds();
    headerArea = r.removeFromTop (44);
    r.reduce (10, 0);
    r.removeFromBottom (10);

    auto knobs = r.removeFromBottom (juce::jlimit (150, 260, getHeight() / 3));
    r.removeFromBottom (10);

    toolbarArea = r.removeFromTop (30);
    r.removeFromTop (6);
    viewArea = r;

    auto tb = toolbarArea;
    for (auto* b : { &drawButton, &lockButton, &resetButton })
        b->setBounds (tb.removeFromLeft (64).reduced (2, 2));
    tb.removeFromLeft (10);
    fitButton.setBounds (tb.removeFromLeft (48).reduced (2, 2));
    statusLabel.setBounds (tb);
    takeView.setBounds (viewArea);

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
    refreshMode();
}

void VocalAudioProcessorEditor::refreshMode()
{
    const bool ara = showsTakeView();
    for (juce::Component* c : { (juce::Component*) &takeView, (juce::Component*) &drawButton, (juce::Component*) &lockButton,
                                (juce::Component*) &resetButton, (juce::Component*) &fitButton })
        c->setVisible (ara);

    if (ara != lastARAMode)
    {
        lastARAMode = ara;
        repaint();
    }
}
} // namespace vocal
