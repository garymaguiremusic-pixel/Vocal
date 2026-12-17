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
    deltaButton.setTooltip ("Delta: hear only what the clean-up and restoration remove (leveling excluded)");
    deltaButton.setColour (juce::TextButton::buttonOnColourId, colours::warning.darker (0.2f));

    // Undo history (ARA mode).
    for (auto* b : { &undoButton, &redoButton, &historyButton })
    {
        b->setColour (juce::TextButton::buttonColourId, colours::panel.brighter (0.08f));
        addAndMakeVisible (*b);
    }
    undoButton.onClick = [this] { processor.undo(); refreshWorkflowButtons(); };
    redoButton.onClick = [this] { processor.redo(); refreshWorkflowButtons(); };
    historyButton.onClick = [this] { showHistoryMenu(); };
    historyButton.setTooltip ("Undo history: jump back or forward to any step");

    // A/B compare (both modes).
    styleToggle (aButton, 1003);
    styleToggle (bButton, 1003);
    copyButton.setColour (juce::TextButton::buttonColourId, colours::panel.brighter (0.08f));
    addAndMakeVisible (copyButton);
    aButton.setTooltip ("Settings A (compare with B)");
    bButton.setTooltip ("Settings B (compare with A)");
    aButton.onClick = [this] { processor.switchAB (vc::ABCompare::Slot::A); refreshWorkflowButtons(); };
    bButton.onClick = [this] { processor.switchAB (vc::ABCompare::Slot::B); refreshWorkflowButtons(); };
    copyButton.onClick = [this] { processor.copyABToOther(); };
    setWantsKeyboardFocus (true);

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
    takeView.onStatusChanged = [this]
    {
        statusLabel.setText (takeView.getStatusText(), juce::dontSendNotification);
        statusLabel.setTooltip (takeView.getTimingText());
    };

    addAndMakeVisible (leveler);
    addAndMakeVisible (cleanup);
    addAndMakeVisible (restore);
    addAndMakeVisible (output);

    setResizable (true, true);
    setResizeLimits (VocalAudioProcessor::minEditorWidth, VocalAudioProcessor::minEditorHeight,
                     VocalAudioProcessor::maxEditorWidth, VocalAudioProcessor::maxEditorHeight);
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
                    h.withTrimmedLeft (190).withTrimmedRight (deltaButton.getToggleState() ? 230 : 70), juce::Justification::centredLeft);
    if (deltaButton.getToggleState())
    {
        // Delta listen is easy to forget: the output is only what's being removed.
        auto badge = h.withTrimmedRight (70).removeFromRight (150).withSizeKeepingCentre (150, 22).toFloat();
        g.setColour (colours::warning);
        g.fillRoundedRectangle (badge, 4.0f);
        g.setColour (colours::background);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText ("DELTA: REMOVED ONLY", badge, juce::Justification::centred);
    }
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
    resized();   // the spectral lane may need a second toolbar row
}

void VocalAudioProcessorEditor::layoutToolbar()
{
    auto tb = toolbarArea.withHeight (30);

    // Right side, both modes: [Undo Redo History]  [A B A>B]  [Delta]
    deltaButton.setBounds (tb.removeFromRight (60).reduced (2, 2));
    tb.removeFromRight (8);
    copyButton.setBounds (tb.removeFromRight (46).reduced (2, 2));
    bButton.setBounds (tb.removeFromRight (30).reduced (2, 2));
    aButton.setBounds (tb.removeFromRight (30).reduced (2, 2));
    if (showsTakeView())
    {
        tb.removeFromRight (8);
        historyButton.setBounds (tb.removeFromRight (66).reduced (2, 2));
        redoButton.setBounds (tb.removeFromRight (52).reduced (2, 2));
        undoButton.setBounds (tb.removeFromRight (52).reduced (2, 2));
    }
    tb.removeFromRight (8);

    sidechainButton.setBounds (tb.withWidth (88).reduced (2, 2));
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
        if (toolbarArea.getHeight() > 40)
            tb = toolbarArea.withTrimmedTop (toolbarArea.getHeight() / 2);   // second row
        else
            tb.removeFromLeft (10);
        attenuateButton.setBounds (tb.removeFromLeft (80).reduced (2, 2));
        interpolateButton.setBounds (tb.removeFromLeft (86).reduced (2, 2));
        reduceSlider.setBounds (tb.removeFromLeft (juce::jlimit (60, 160, tb.getWidth() - 60)).reduced (2, 3));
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

    // The spectral tools need a second row when the window is narrow.
    const bool twoRows = showsTakeView() && takeView.getLane() == TakeView::Lane::Spectral && getWidth() < 1080;
    toolbarArea = r.removeFromTop (twoRows ? 62 : 30);
    r.removeFromTop (6);
    viewArea = r;

    layoutToolbar();
    statusLabel.setBounds (headerArea.reduced (14, 0).withTrimmedLeft (130).withTrimmedRight (deltaButton.getToggleState() ? 230 : 70));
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
    refreshWorkflowButtons();
}

void VocalAudioProcessorEditor::refreshWorkflowButtons()
{
    const bool ara = showsTakeView() && processor.isARAMode();
    undoButton.setEnabled (ara && processor.canUndo());
    redoButton.setEnabled (ara && processor.canRedo());
    historyButton.setEnabled (ara && (processor.canUndo() || processor.canRedo()));
    undoButton.setTooltip (undoButton.isEnabled() ? "Undo " + processor.undoLabel() + " (Ctrl+Z)" : juce::String ("Nothing to undo"));
    redoButton.setTooltip (redoButton.isEnabled() ? "Redo " + processor.redoLabel() + " (Ctrl+Shift+Z)" : juce::String ("Nothing to redo"));

    const bool isA = processor.activeABSlot() == vc::ABCompare::Slot::A;
    aButton.setToggleState (isA, juce::dontSendNotification);
    bButton.setToggleState (! isA, juce::dontSendNotification);
    copyButton.setButtonText (isA ? "A>B" : "B>A");
    copyButton.setTooltip (isA ? "Copy the current settings (A) to B" : "Copy the current settings (B) to A");

    // The header shows a DELTA badge while delta listen is on.
    const bool delta = deltaButton.getToggleState();
    if (delta != lastDelta) { lastDelta = delta; resized(); repaint (headerArea); }
}

void VocalAudioProcessorEditor::showHistoryMenu()
{
    const auto [labels, position] = processor.historySteps();
    juce::PopupMenu menu;
    menu.addSectionHeader ("Undo history (click a step to go back to it)");
    menu.addItem (1, "Start (no edits)", true, position == 0);
    // Newest last, as in most editors; keep the menu a sensible size.
    const int first = juce::jmax (0, labels.size() - 40);
    if (first > 0) menu.addItem (-1, "... " + juce::String (first) + " older steps", false, false);
    for (int i = first; i < labels.size(); ++i)
    {
        const bool applied = i < position;
        menu.addItem (i + 2, (applied ? "" : "(undone) ") + labels[i], true, i + 1 == position);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (historyButton),
                        [safe = juce::Component::SafePointer<VocalAudioProcessorEditor> (this)] (int result)
                        {
                            if (safe == nullptr || result <= 0) return;
                            safe->processor.jumpToHistory (result - 1);
                            safe->refreshWorkflowButtons();
                        });
}

bool VocalAudioProcessorEditor::keyPressed (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    if (mods.isCommandDown() && (code == 'Z' || code == 'z') && ! mods.isShiftDown()) { processor.undo(); refreshWorkflowButtons(); return true; }
    if (mods.isCommandDown() && ((code == 'Z' || code == 'z') || code == 'Y' || code == 'y')) { processor.redo(); refreshWorkflowButtons(); return true; }
    if (! mods.isAnyModifierKeyDown() && showsTakeView())
    {
        if (code == 'G' || code == 'g') { selectLane (TakeView::Lane::Gain); return true; }
        if (code == 'S' || code == 's') { selectLane (TakeView::Lane::Spectral); return true; }
        if (code == 'F' || code == 'f') { takeView.zoomToFit(); return true; }
    }
    return false;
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
    for (juce::Component* c : { (juce::Component*) &realtimeView, (juce::Component*) &sidechainButton })
        c->setVisible (! ara);
    for (juce::Component* c : { (juce::Component*) &undoButton, (juce::Component*) &redoButton, (juce::Component*) &historyButton })
        c->setVisible (ara);

    if (ara != lastARAMode)
    {
        lastARAMode = ara;
        leveler.setKnobVisible (4, ! ara);   // SC Offset only applies to the real-time rider
        resized();
        repaint();
    }
}
} // namespace vocal
