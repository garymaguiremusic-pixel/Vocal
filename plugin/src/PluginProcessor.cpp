#include "PluginProcessor.h"
#include "ara/DocumentController.h"
#include "ui/PluginEditor.h"

#include "vocalcore/StateContainer.h"

namespace vocal
{
VocalAudioProcessor::VocalAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)
                         #if VOCAL_WITH_SIDECHAIN
                          // Backing-mix sidechain for the real-time rider (M7). Off by default.
                          .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)
                         #endif
                          ),
      parameters (*this, nullptr, "VocalParams", params::createLayout())
{
    outputGainDb = parameters.getRawParameterValue (params::outputGain.id);
}

void VocalAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    prepareToPlayForARA (sampleRate, samplesPerBlock, getMainBusNumOutputChannels(), getProcessingPrecision());
    outputGain.reset (sampleRate, 0.02);
    outputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputGainDb->load()));
}

void VocalAudioProcessor::releaseResources()
{
    releaseResourcesForARA();
}

bool VocalAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();

    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    if (in != out)
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.inputBuses[1];
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void VocalAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    auto main = getBusBuffer (buffer, false, 0);

    // ARA mode: the playback renderer replaces the input with the processed take.
    if (processBlockForARA (main, isRealtime(), getPlayHead()))
        return;

    processRealtime (main);
}

void VocalAudioProcessor::processRealtime (juce::AudioBuffer<float>& main)
{
    // M1: pass-through with output gain. The rider and clean-up chain arrive in M7.
    outputGain.setTargetValue (juce::Decibels::decibelsToGain (outputGainDb->load()));

    if (! outputGain.isSmoothing())
    {
        main.applyGain (outputGain.getTargetValue());
        return;
    }

    const auto n = main.getNumSamples();
    const auto start = outputGain.getCurrentValue();
    outputGain.skip (n);
    main.applyGainRamp (0, n, start, outputGain.getCurrentValue());
}

double VocalAudioProcessor::getTailLengthSeconds() const
{
    double tail = 0.0;
    if (getTailLengthSecondsForARA (tail))
        return tail;
    return 0.0;
}

juce::AudioProcessorEditor* VocalAudioProcessor::createEditor()
{
    return new VocalAudioProcessorEditor (*this);
}

//==============================================================================
// State: StateContainer(version) wrapping the APVTS XML plus editor size.
void VocalAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();
    state.setProperty ("editorWidth", editorWidth, nullptr);
    state.setProperty ("editorHeight", editorHeight, nullptr);

    juce::MemoryOutputStream xmlBytes;
    if (auto xml = state.createXml())
        xml->writeTo (xmlBytes);

    const auto wrapped = vc::StateContainer::wrap ({ static_cast<const std::uint8_t*> (xmlBytes.getData()), xmlBytes.getDataSize() });
    destData.replaceAll (wrapped.data(), wrapped.size());
}

void VocalAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const auto unwrapped = vc::StateContainer::unwrap ({ static_cast<const std::uint8_t*> (data), (size_t) sizeInBytes });
    if (! unwrapped)
        return;   // not ours, corrupt, or from a newer version: keep current settings

    const auto xml = juce::parseXML (juce::String::fromUTF8 (reinterpret_cast<const char*> (unwrapped->payload.data()),
                                                             (int) unwrapped->payload.size()));
    if (xml == nullptr || ! xml->hasTagName (parameters.state.getType()))
        return;

    auto tree = juce::ValueTree::fromXml (*xml);
    editorWidth = tree.getProperty ("editorWidth", editorWidth);
    editorHeight = tree.getProperty ("editorHeight", editorHeight);
    parameters.replaceState (tree);
}
} // namespace vocal

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new vocal::VocalAudioProcessor();
}

const ARA::ARAFactory* JUCE_CALLTYPE createARAFactory()
{
    return juce::ARADocumentControllerSpecialisation::createARAFactory<vocal::DocumentController>();
}
