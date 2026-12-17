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
    for (std::size_t i = 0; i < params::all.size(); ++i)
        paramValues[i] = parameters.getRawParameterValue (params::all[i]->id);
    deltaValue = parameters.getRawParameterValue (params::deltaListen);
    sidechainValue = parameters.getRawParameterValue (params::sidechainOn);
    startTimerHz (15);   // syncs knobs <-> the current take's edit document in ARA mode
}

VocalAudioProcessor::~VocalAudioProcessor()
{
    stopTimer();
    if (auto* view = getEditorView())
        view->removeListener (this);
}

//==============================================================================
float VocalAudioProcessor::value (const params::Spec& s) const noexcept
{
    for (std::size_t i = 0; i < params::all.size(); ++i)
        if (params::all[i] == &s) return paramValues[i]->load (std::memory_order_relaxed);
    return s.def;
}

void VocalAudioProcessor::didBindToARA() noexcept
{
    AudioProcessorARAExtension::didBindToARA();
    updateLatency();   // ARA playback is rendered ahead: no latency
    if (auto* view = getEditorView())
        view->addListener (this);
}

void VocalAudioProcessor::onNewSelection (const juce::ARAViewSelection& selection)
{
    selectedModels.clear();
    for (auto* region : selection.getEffectivePlaybackRegions<juce::ARAPlaybackRegion>())
        if (auto* mod = dynamic_cast<VocalAudioModification*> (region->getAudioModification()))
            selectedModels.push_back (mod->model);
}

std::vector<std::shared_ptr<ModificationModel>> VocalAudioProcessor::getTargetModels()
{
    JUCE_ASSERT_MESSAGE_THREAD
    std::vector<std::shared_ptr<ModificationModel>> out;
    auto add = [&out] (std::shared_ptr<ModificationModel> m)
    {
        if (m != nullptr && m->isAlive() && std::find (out.begin(), out.end(), m) == out.end())
            out.push_back (std::move (m));
    };

    for (const auto& w : selectedModels)
        add (w.lock());

    if (out.empty())
        if (auto* renderer = getPlaybackRenderer())
            for (auto* region : renderer->getPlaybackRegions())
                if (auto* mod = dynamic_cast<VocalAudioModification*> (region->getAudioModification()))
                    add (mod->model);
    return out;
}

std::shared_ptr<ModificationModel> VocalAudioProcessor::getCurrentModel()
{
    auto targets = getTargetModels();
    return targets.empty() ? nullptr : targets.front();
}

void VocalAudioProcessor::editCurrent (const std::function<void (vc::EditDocument&)>& change)
{
    if (auto model = getCurrentModel())
    {
        auto doc = model->getEdits();
        change (doc);
        model->setEdits (doc);
    }
}

//==============================================================================
vc::LevelerSettings VocalAudioProcessor::levelerFromParams() const
{
    auto v = [this] (const params::Spec& s) { return value (s); };
    return { v (params::target), v (params::range), v (params::speed), v (params::preserve), true };
}

vc::CleanupSettings VocalAudioProcessor::cleanupFromParams() const
{
    auto v = [this] (const params::Spec& s) { return value (s); };
    return { v (params::breathGain), v (params::sibilanceGain), v (params::plosiveAmount),
             v (params::clickInWords), v (params::clickBetween), v (params::outputGain) };
}

vc::RestoreSettings VocalAudioProcessor::restoreFromParams() const
{
    auto v = [this] (const params::Spec& s) { return value (s); };
    return { v (params::dereverb), v (params::isolation) };
}

vc::rt::Settings VocalAudioProcessor::realtimeFromParams() const noexcept
{
    vc::rt::Settings s;
    s.leveler = levelerFromParams();
    s.cleanup = cleanupFromParams();
    s.restore = restoreFromParams();
    s.useSidechain = sidechainValue->load (std::memory_order_relaxed) > 0.5f;
    s.sidechainOffsetDb = value (params::scOffset);
    s.delta = deltaValue->load (std::memory_order_relaxed) > 0.5f;
    return s;
}

void VocalAudioProcessor::loadParamsFrom (const vc::EditDocument& doc)
{
    auto set = [this] (const params::Spec& s, float value)
    {
        if (auto* p = parameters.getParameter (s.id))
            p->setValueNotifyingHost (p->convertTo0to1 (value));
    };
    set (params::target, doc.leveler.targetLufs);
    set (params::range, doc.leveler.rangeDb);
    set (params::speed, doc.leveler.speedPercent);
    set (params::preserve, doc.leveler.preservePercent);
    set (params::breathGain, doc.cleanup.breathGainDb);
    set (params::sibilanceGain, doc.cleanup.sibilanceGainDb);
    set (params::plosiveAmount, doc.cleanup.plosivePercent);
    set (params::clickInWords, doc.cleanup.clickInWordsPercent);
    set (params::clickBetween, doc.cleanup.clickBetweenPercent);
    set (params::outputGain, doc.cleanup.outputGainDb);
    set (params::dereverb, doc.restore.dereverbPercent);
    set (params::isolation, doc.restore.isolationPercent);
    appliedLeveler = doc.leveler;
    appliedCleanup = doc.cleanup;
    appliedRestore = doc.restore;
}

void VocalAudioProcessor::timerCallback()
{
    if (! isBoundToARA())
        return;

    // Selection moved to another take: show its settings on the knobs.
    auto current = getCurrentModel();
    if (current != lastCurrent.lock())
    {
        lastCurrent = current;
        if (current != nullptr)
            loadParamsFrom (current->getEdits());
        return;
    }

    // Knobs moved: write the new settings into every target take.
    const auto lev = levelerFromParams();
    const auto cln = cleanupFromParams();
    const auto rst = restoreFromParams();
    if (lev == appliedLeveler && cln == appliedCleanup && rst == appliedRestore)
        return;
    appliedLeveler = lev;
    appliedCleanup = cln;
    appliedRestore = rst;

    for (auto& model : getTargetModels())
    {
        auto doc = model->getEdits();
        doc.leveler = lev;
        doc.cleanup = cln;
        doc.restore = rst;
        model->setEdits (doc);
    }
}

void VocalAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    prepareToPlayForARA (sampleRate, samplesPerBlock, getMainBusNumOutputChannels(), getProcessingPrecision());

    const int channels = std::max ({ 1, getMainBusNumInputChannels(), getMainBusNumOutputChannels() });
    realtime.prepare (sampleRate, samplesPerBlock, channels);
    realtime.setSettings (realtimeFromParams());
    realtime.reset();
    bypassDelay.setSize (channels, std::max (1, realtime.latencySamples()));
    bypassDelay.clear();
    bypassPos = 0;
    updateLatency();
}

void VocalAudioProcessor::updateLatency()
{
    setLatencySamples (isBoundToARA() ? 0 : realtime.latencySamples());
}

bool VocalAudioProcessor::hasSidechainInput() const
{
   #if VOCAL_WITH_SIDECHAIN
    if (getBusCount (true) > 1)
        if (auto* bus = getBus (true, 1))
            return bus->isEnabled() && bus->getNumberOfChannels() > 0;
   #endif
    return false;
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

    processRealtime (buffer);
}

void VocalAudioProcessor::processRealtime (juce::AudioBuffer<float>& buffer)
{
    auto main = getBusBuffer (buffer, false, 0);
    realtime.setSettings (realtimeFromParams());

   #if VOCAL_WITH_SIDECHAIN
    if (hasSidechainInput())
    {
        // A view into buffer (built in place: copy-assigning an AudioBuffer would allocate).
        const auto side = getBusBuffer (buffer, true, 1);
        realtime.process (main.getArrayOfWritePointers(), main.getNumChannels(), main.getNumSamples(),
                          side.getArrayOfReadPointers(), side.getNumChannels());
        return;
    }
   #endif
    realtime.process (main.getArrayOfWritePointers(), main.getNumChannels(), main.getNumSamples());
}

void VocalAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    // Host bypass: pass the input through, delayed by the reported latency so
    // the track stays in time when bypass is toggled.
    auto main = getBusBuffer (buffer, false, 0);
    const int delay = bypassDelay.getNumSamples();
    if (getLatencySamples() == 0 || delay <= 1)
        return;

    const int channels = std::min (main.getNumChannels(), bypassDelay.getNumChannels());
    for (int i = 0; i < main.getNumSamples(); ++i)
    {
        for (int c = 0; c < channels; ++c)
        {
            auto* d = bypassDelay.getWritePointer (c);
            const float in = main.getSample (c, i);
            main.setSample (c, i, d[bypassPos]);
            d[bypassPos] = in;
        }
        bypassPos = (bypassPos + 1) % delay;
    }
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
