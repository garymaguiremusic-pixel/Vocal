#include "PluginEditor.h"

#include <algorithm>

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
    // Text scales with the knob so all twelve labels fit at the smallest size.
    label.setFont (juce::FontOptions (juce::jlimit (10.0f, 14.0f, (float) r.getWidth() / 5.0f)));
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
    g.drawFittedText (title.toUpperCase(), getLocalBounds().reduced (10, 6).removeFromTop (16), juce::Justification::left, 1, 0.7f);
}

int KnobGroup::numKnobs() const
{
    return (int) std::count_if (knobs.begin(), knobs.end(), [] (const auto& k) { return k->isVisible(); });
}

void KnobGroup::setKnobVisible (int index, bool visible)
{
    if (index >= 0 && index < (int) knobs.size() && knobs[(std::size_t) index]->isVisible() != visible)
    {
        knobs[(std::size_t) index]->setVisible (visible);
        resized();
    }
}

void KnobGroup::resized()
{
    auto r = getLocalBounds().reduced (8);
    r.removeFromTop (20);
    if (numKnobs() == 0) return;
    const int w = r.getWidth() / numKnobs();
    for (auto& k : knobs)
        if (k->isVisible())
            k->setBounds (r.removeFromLeft (w).reduced (2, 0));
}

//==============================================================================
VocalAudioProcessorEditor::VocalAudioProcessorEditor (VocalAudioProcessor& p)
    : AudioProcessorEditor (&p),
      AudioProcessorEditorARAExtension (&p),
      processor (p),
      takeView (p),
      realtimeView (p),
      sidechainAttachment (p.parameters, params::sidechainOn, sidechainButton),
      deltaAttachment (p.parameters, params::deltaListen, deltaButton),
      leveler ("Leveler", p.parameters, { &params::target, &params::range, &params::speed, &params::preserve, &params::scOffset }),
      cleanup ("Clean-up", p.parameters, { &params::breathGain, &params::sibilanceGain, &params::plosiveAmount,
                                           &params::clickInWords, &params::clickBetween }),
      restore ("Restore", p.parameters, { &params::dereverb, &params::isolation }),
      output ("Output", p.parameters, { &params::outputGain })
{
    setLookAndFeel (&lookAndFeel);

    addAndMakeVisible (takeView);
    addChildComponent (realtimeView);
    auto styleToggle = [this] (juce::TextButton& b, int group)
    {
        b.setClickingTogglesState (true);
        if (group != 0) b.setRadioGroupId (group);
        b.setColour (juce::TextButton::buttonOnColourId, colours::accent.darker (0.3f));
        b.setColour (juce::TextButton::buttonColourId, colours::panel.brighter (0.08f));
        addAndMakeVisible (b);
    };
    styleToggle (gainLaneButton, 1000);
    styleToggle (spectralLaneButton, 1000);
    gainLaneButton.setTooltip ("Leveler gain curve and waveform");
    spectralLaneButton.setTooltip ("Spectral editor: paint or lasso noises (coughs, squeaks, buzz) and remove them");
    gainLaneButton.onClick = [this] { if (gainLaneButton.getToggleState()) selectLane (TakeView::Lane::Gain); };
    spectralLaneButton.onClick = [this] { if (spectralLaneButton.getToggleState()) selectLane (TakeView::Lane::Spectral); };
    gainLaneButton.setToggleState (true, juce::dontSendNotification);

    // Real-time mode toggles (parameters: automatable, saved with the session).
    styleToggle (sidechainButton, 0);
    styleToggle (deltaButton, 0);
    sidechainButton.setTooltip ("Sidechain: the rider levels the vocal against the backing mix on the sidechain input (+ SC Offset)");
    deltaButton.setTooltip ("Delta: hear only what the clean-up and restoration remove");

    for (auto* b : { &drawButton, &lockButton, &resetButton, &brushButton, &lassoButton, &eraseButton })
        styleToggle (*b, 1001);
    drawButton.setTooltip ("Draw gain: drag on the take (height = dB)");
    lockButton.setTooltip ("Lock: drag across a span to freeze its current gain");
    resetButton.setTooltip ("Reset: drag across a span to return it to automatic levelling");
    brushButton.setTooltip ("Brush: paint a spectral selection");
    lassoButton.setTooltip ("Lasso: draw round a spectral selection");
    eraseButton.setTooltip ("Erase: paint to remove parts of selections");
    drawButton.onClick  = [this] { selectTool (TakeView::Tool::Draw); };
    lockButton.onClick  = [this] { selectTool (TakeView::Tool::Lock); };
    resetButton.onClick = [this] { selectTool (TakeView::Tool::Reset); };
    brushButton.onClick = [this] { selectTool (TakeView::Tool::Brush); };
    lassoButton.onClick = [this] { selectTool (TakeView::Tool::Lasso); };
    eraseButton.onClick = [this] { selectTool (TakeView::Tool::Erase); };
    drawButton.setToggleState (true, juce::dontSendNotification);

    styleToggle (attenuateButton, 1002);
    styleToggle (interpolateButton, 1002);
    attenuateButton.setTooltip ("New selections are turned down by the amount on the right");
    interpolateButton.setTooltip ("New selections are rebuilt from the audio just before and after them");
    attenuateButton.onClick = [this] { takeView.setSpectralAction (vc::SpectralAction::Attenuate); reduceSlider.setEnabled (true); };
    interpolateButton.onClick = [this] { takeView.setSpectralAction (vc::SpectralAction::Interpolate); reduceSlider.setEnabled (false); };
    attenuateButton.setToggleState (true, juce::dontSendNotification);

    reduceSlider.setSliderStyle (juce::Slider::LinearBar);
    reduceSlider.setRange (-96.0, 0.0, StepKnob::kStep);
    reduceSlider.setValue (takeView.getSpectralGainDb(), juce::dontSendNotification);
    reduceSlider.setTextValueSuffix (" dB");
    reduceSlider.setDoubleClickReturnValue (true, -24.0);
    reduceSlider.setTooltip ("Attenuation for new selections (1 dB steps; mouse wheel moves one step)");
    reduceSlider.setColour (juce::Slider::trackColourId, colours::warning.withAlpha (0.5f));
    reduceSlider.onValueChange = [this] { takeView.setSpectralGainDb ((float) reduceSlider.getValue()); };
    addAndMakeVisible (reduceSlider);

    styleToggle (afterButton, 0);
    afterButton.setTooltip ("Show the processed spectrogram instead of the original");
    afterButton.onClick = [this] { takeView.setShowProcessedSpectrum (afterButton.getToggleState()); };

    fitButton.setTooltip ("Zoom to fit (or double-click the take)");
    fitButton.onClick = [this] { takeView.zoomToFit(); };
    fitButton.setColour (juce::TextButton::buttonColourId, colours::panel.brighter (0.08f));
    addAndMakeVisible (fitButton);

    statusLabel.setColour (juce::Label::textColourId, colours::dimText);
    statusLabel.setJustificationType (juce::Justification::centredRight);
    statusLabel.setMinimumHorizontalScale (0.7f);
    addAndMakeVisible (statusLabel);
    takeView.onStatusChanged = [this] { statusLabel.setText (takeView.getStatusText(), juce::dontSendNotification); };

    addAndMakeVisible (leveler);
    addAndMakeVisible (cleanup);
    addAndMakeVisible (restore);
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
    g.drawText (ara ? "ARA" : "REAL-TIME", h.withTrimmedLeft (90), juce::Justification::centredLeft);
    g.setColour (colours::dimText);
    g.drawText ("v" VOCAL_VERSION_STRING, h, juce::Justification::centredRight);
    if (! ara)
        g.drawText ("Insert mode. Open the plug-in through ARA for the take editor.",
                    h.withTrimmedLeft (190).withTrimmedRight (70), juce::Justification::centredLeft);
}

void VocalAudioProcessorEditor::selectTool (TakeView::Tool t)
{
    takeView.setTool (t);
}

void VocalAudioProcessorEditor::selectLane (TakeView::Lane l)
{
    takeView.setLane (l);
    (l == TakeView::Lane::Gain ? gainLaneButton : spectralLaneButton).setToggleState (true, juce::dontSendNotification);
    (l == TakeView::Lane::Gain ? drawButton : brushButton).setToggleState (true, juce::dontSendNotification);
    refreshMode();
    layoutToolbar();
}

void VocalAudioProcessorEditor::layoutToolbar()
{
    auto tb = toolbarArea;
    {
        auto rt = tb;
        sidechainButton.setBounds (rt.removeFromLeft (88).reduced (2, 2));
        deltaButton.setBounds (rt.removeFromLeft (64).reduced (2, 2));
    }
    gainLaneButton.setBounds (tb.removeFromLeft (60).reduced (2, 2));
    spectralLaneButton.setBounds (tb.removeFromLeft (72).reduced (2, 2));
    tb.removeFromLeft (10);

    const bool spectral = takeView.getLane() == TakeView::Lane::Spectral;
    for (auto* b : spectral ? std::initializer_list<juce::TextButton*> { &brushButton, &lassoButton, &eraseButton }
                            : std::initializer_list<juce::TextButton*> { &drawButton, &lockButton, &resetButton })
        b->setBounds (tb.removeFromLeft (58).reduced (2, 2));
    tb.removeFromLeft (10);
    fitButton.setBounds (tb.removeFromLeft (44).reduced (2, 2));

    if (spectral)
    {
        tb.removeFromLeft (10);
        attenuateButton.setBounds (tb.removeFromLeft (80).reduced (2, 2));
        interpolateButton.setBounds (tb.removeFromLeft (86).reduced (2, 2));
        reduceSlider.setBounds (tb.removeFromLeft (juce::jlimit (70, 140, tb.getWidth() - 60)).reduced (2, 3));
        tb.removeFromLeft (6);
        afterButton.setBounds (tb.removeFromLeft (52).reduced (2, 2));
    }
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

    layoutToolbar();
    statusLabel.setBounds (headerArea.reduced (14, 0).withTrimmedLeft (130).withTrimmedRight (70));
    takeView.setBounds (viewArea);
    realtimeView.setBounds (viewArea);

    const int total = leveler.numKnobs() + cleanup.numKnobs() + restore.numKnobs() + output.numKnobs();
    const int unit = (knobs.getWidth() - 30) / total;
    leveler.setBounds (knobs.removeFromLeft (unit * leveler.numKnobs()));
    knobs.removeFromLeft (10);
    cleanup.setBounds (knobs.removeFromLeft (unit * cleanup.numKnobs()));
    knobs.removeFromLeft (10);
    restore.setBounds (knobs.removeFromLeft (unit * restore.numKnobs()));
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
    const bool spectral = takeView.getLane() == TakeView::Lane::Spectral;
    for (juce::Component* c : { (juce::Component*) &takeView, (juce::Component*) &gainLaneButton, (juce::Component*) &spectralLaneButton,
                                (juce::Component*) &fitButton, (juce::Component*) &statusLabel })
        c->setVisible (ara);
    for (juce::Component* c : { (juce::Component*) &drawButton, (juce::Component*) &lockButton, (juce::Component*) &resetButton })
        c->setVisible (ara && ! spectral);
    for (juce::Component* c : { (juce::Component*) &brushButton, (juce::Component*) &lassoButton, (juce::Component*) &eraseButton,
                                (juce::Component*) &attenuateButton, (juce::Component*) &interpolateButton,
                                (juce::Component*) &reduceSlider, (juce::Component*) &afterButton })
        c->setVisible (ara && spectral);
    for (juce::Component* c : { (juce::Component*) &realtimeView, (juce::Component*) &sidechainButton, (juce::Component*) &deltaButton })
        c->setVisible (! ara);

    if (ara != lastARAMode)
    {
        lastARAMode = ara;
        leveler.setKnobVisible (4, ! ara);   // SC Offset only applies to the real-time rider
        resized();
        repaint();
    }
}
} // namespace vocal
