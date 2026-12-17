#include "PluginProcessor.h"
#include "ara/DocumentController.h"
#include "ara/PlaybackRenderer.h"
#include "ui/PluginEditor.h"

#include "vocalcore/StateContainer.h"

#include <optional>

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

DocumentController* VocalAudioProcessor::getVocalDocumentController() const noexcept
{
    ARA::PlugIn::DocumentController* dc = nullptr;
    if (auto* r = getPlaybackRenderer()) dc = r->getDocumentController();
    else if (auto* v = getEditorView()) dc = v->getDocumentController();
    return dc != nullptr ? juce::ARADocumentControllerSpecialisation::getSpecialisedDocumentController<DocumentController> (dc) : nullptr;
}

void VocalAudioProcessor::editCurrent (const std::function<void (vc::EditDocument&)>& change,
                                       const juce::String& label, std::uint64_t mergeKey)
{
    auto model = getCurrentModel();
    if (model == nullptr) return;
    if (auto* dc = getVocalDocumentController())
        dc->applyEdit ({ model }, change, label, mergeKey);
    else
    {
        auto doc = model->getEdits();
        change (doc);
        model->setEdits (doc);
    }
}

//==============================================================================
bool VocalAudioProcessor::canUndo() { auto* dc = getVocalDocumentController(); return dc != nullptr && dc->getHistory().canUndo(); }
bool VocalAudioProcessor::canRedo() { auto* dc = getVocalDocumentController(); return dc != nullptr && dc->getHistory().canRedo(); }
juce::String VocalAudioProcessor::undoLabel() { auto* dc = getVocalDocumentController(); return dc != nullptr ? juce::String (dc->getHistory().undoLabel()) : juce::String(); }
juce::String VocalAudioProcessor::redoLabel() { auto* dc = getVocalDocumentController(); return dc != nullptr ? juce::String (dc->getHistory().redoLabel()) : juce::String(); }
void VocalAudioProcessor::undo() { if (auto* dc = getVocalDocumentController()) dc->undo(); }
void VocalAudioProcessor::redo() { if (auto* dc = getVocalDocumentController()) dc->redo(); }
void VocalAudioProcessor::jumpToHistory (int position) { if (auto* dc = getVocalDocumentController()) dc->jumpTo ((size_t) juce::jmax (0, position)); }
void VocalAudioProcessor::closeEditGesture() { if (auto* dc = getVocalDocumentController()) dc->closeGesture(); }

std::pair<juce::StringArray, int> VocalAudioProcessor::historySteps()
{
    juce::StringArray labels;
    auto* dc = getVocalDocumentController();
    if (dc == nullptr) return { labels, 0 };
    const auto& h = dc->getHistory();
    for (const auto& s : h.getSteps()) labels.add (s.label);
    return { labels, (int) h.getPosition() };
}

void VocalAudioProcessor::historyMoved()
{
    // Undo/redo may have changed the current take's settings: show them.
    if (auto current = getCurrentModel())
    {
        const auto doc = current->getEdits();
        if (doc.leveler != appliedLeveler || doc.cleanup != appliedCleanup || doc.restore != appliedRestore)
            loadParamsFrom (doc);
    }
}

//==============================================================================
vc::ABCompare::Values VocalAudioProcessor::currentKnobValues() const
{
    vc::ABCompare::Values v;
    for (const auto* s : params::all) v[s->id] = value (*s);
    return v;
}

void VocalAudioProcessor::loadKnobValues (const vc::ABCompare::Values& values)
{
    for (const auto& [id, val] : values)
        if (auto* p = parameters.getParameter (id))
            p->setValueNotifyingHost (p->convertTo0to1 (p->getNormalisableRange().getRange().clipValue (val)));
}

void VocalAudioProcessor::switchAB (vc::ABCompare::Slot slot)
{
    if (auto values = ab.switchTo (slot, currentKnobValues()))
    {
        pendingEditLabel = slot == vc::ABCompare::Slot::A ? "Switch to A" : "Switch to B";
        closeEditGesture();
        loadKnobValues (*values);
    }
}

void VocalAudioProcessor::copyABToOther()
{
    ab.copyActiveToOther (currentKnobValues());
}

juce::String VocalAudioProcessor::describeKnobChange() const
{
    struct { const vc::LevelerSettings& leveler; const vc::CleanupSettings& cleanup; const vc::RestoreSettings& restore; }
        applied { appliedLeveler, appliedCleanup, appliedRestore };
    auto old = [&] (const params::Spec& s) -> float
    {
        if (&s == &params::target) return applied.leveler.targetLufs;
        if (&s == &params::range) return applied.leveler.rangeDb;
        if (&s == &params::speed) return applied.leveler.speedPercent;
        if (&s == &params::preserve) return applied.leveler.preservePercent;
        if (&s == &params::breathGain) return applied.cleanup.breathGainDb;
        if (&s == &params::sibilanceGain) return applied.cleanup.sibilanceGainDb;
        if (&s == &params::plosiveAmount) return applied.cleanup.plosivePercent;
        if (&s == &params::clickInWords) return applied.cleanup.clickInWordsPercent;
        if (&s == &params::clickBetween) return applied.cleanup.clickBetweenPercent;
        if (&s == &params::outputGain) return applied.cleanup.outputGainDb;
        if (&s == &params::dereverb) return applied.restore.dereverbPercent;
        if (&s == &params::isolation) return applied.restore.isolationPercent;
        return value (s);   // not part of the edit document (SC Offset)
    };
    juce::StringArray changed;
    const params::Spec* only = nullptr;
    for (const auto* s : params::all)
        if (! juce::approximatelyEqual (old (*s), value (*s))) { changed.add (s->name); only = s; }
    if (changed.size() == 1)
        return juce::String (only->name) + " " + juce::String (juce::roundToInt (value (*only))) + " " + only->unit;
    return changed.isEmpty() ? juce::String ("Settings") : changed.joinIntoString (", ");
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
    if (auto* dc = getVocalDocumentController())
    {
        const auto revision = dc->getHistoryRevision();
        if (revision != seenHistoryRevision)
        {
            seenHistoryRevision = revision;
            historyMoved();
        }
    }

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
    const auto label = pendingEditLabel.isNotEmpty() ? pendingEditLabel : describeKnobChange();
    // One knob drag (same knobs moving) merges into one undo step; an A/B switch never merges.
    const auto mergeKey = pendingEditLabel.isNotEmpty() ? 0 : (std::uint64_t) label.upToLastOccurrenceOf (" ", false, false).hashCode64() | 1;
    pendingEditLabel = {};
    appliedLeveler = lev;
    appliedCleanup = cln;
    appliedRestore = rst;

    auto change = [lev, cln, rst] (vc::EditDocument& doc)
    {
        doc.leveler = lev;
        doc.cleanup = cln;
        doc.restore = rst;
    };
    if (auto* dc = getVocalDocumentController())
        dc->applyEdit (getTargetModels(), change, label, mergeKey);
    else
        for (auto& model : getTargetModels())
        {
            auto doc = model->getEdits();
            change (doc);
            model->setEdits (doc);
        }
}

void VocalAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    prepareToPlayForARA (sampleRate, samplesPerBlock, getMainBusNumOutputChannels(), getProcessingPrecision());
    preparedRate = sampleRate;
    cpuLoad = 0.0f;
    cpuPeak = 0.0f;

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
    const auto start = juce::Time::getHighResolutionTicks();
    auto main = getBusBuffer (buffer, false, 0);

    // ARA mode: the playback renderer replaces the input with the processed take.
    if (auto* renderer = getPlaybackRenderer<PlaybackRenderer>())
        renderer->setDelta (deltaValue->load (std::memory_order_relaxed) > 0.5f);
    if (! processBlockForARA (main, isRealtime(), getPlayHead()))
        processRealtime (buffer);

    measureCpu (start, buffer.getNumSamples());
}

void VocalAudioProcessor::measureCpu (std::int64_t startTicks, int numSamples) noexcept
{
    const double sr = preparedRate;
    if (sr <= 0.0 || numSamples <= 0) return;
    const double blockSec = numSamples / sr;
    const double used = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - startTicks);
    const auto load = float (100.0 * used / blockSec);

    const float a = float (std::min (1.0, blockSec / 1.0));   // ~1 s smoothing
    cpuLoad.store (cpuLoad.load (std::memory_order_relaxed) + a * (load - cpuLoad.load (std::memory_order_relaxed)),
                   std::memory_order_relaxed);
    cpuPeakAge += blockSec;
    if (load > cpuPeak.load (std::memory_order_relaxed) || cpuPeakAge > 2.0)
    {
        cpuPeak.store (load, std::memory_order_relaxed);
        cpuPeakAge = 0.0;
    }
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
    state.removeChild (state.getChildWithName ("AB"), nullptr);
    {
        // A/B slots, keyed by parameter ID (see vc::ABCompare).
        juce::ValueTree abTree ("AB");
        abTree.setProperty ("active", ab.active() == vc::ABCompare::Slot::A ? "A" : "B", nullptr);
        for (auto slot : { vc::ABCompare::Slot::A, vc::ABCompare::Slot::B })
        {
            juce::ValueTree t (slot == vc::ABCompare::Slot::A ? "A" : "B");
            for (const auto& [id, v] : ab.stored (slot)) t.setProperty (juce::Identifier (id), v, nullptr);
            abTree.appendChild (t, nullptr);
        }
        state.appendChild (abTree, nullptr);
    }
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
    if (data == nullptr || sizeInBytes <= 0)
        return;
    const auto unwrapped = vc::StateContainer::unwrap ({ static_cast<const std::uint8_t*> (data), (size_t) sizeInBytes });
    if (! unwrapped)
        return;   // not ours, corrupt, or from a newer version: keep current settings

    // Saved state is never trusted. Only what we know is read: PARAM entries
    // for parameters that exist (finite values, clamped to the range), the
    // A/B slots and the editor size. Anything else is ignored, so a damaged
    // file cannot put NaN into a parameter or trip JUCE's parser assertions.
    const auto* text = reinterpret_cast<const char*> (unwrapped->payload.data());
    const auto length = (int) unwrapped->payload.size();
    // We only ever write ASCII: control characters or high bytes mean damage.
    if (! std::all_of (text, text + length, [] (char c) { return c == '\n' || c == '\r' || c == '\t' || (c >= 0x20 && c < 0x7f); }))
        return;
    const auto xml = juce::parseXML (juce::String::fromUTF8 (text, length));
    if (xml == nullptr || xml->getTagName() != parameters.state.getType().toString())
        return;

    auto finiteAttribute = [] (const juce::XmlElement& e, const juce::String& name, double& out)
    {
        if (! e.hasAttribute (name)) return false;
        const auto v = e.getStringAttribute (name).trim();
        if (! v.containsOnly ("0123456789+-.eE")) return false;   // rejects "nan", "inf" and junk
        out = v.getDoubleValue();
        return std::isfinite (out);
    };
    auto clampToParameter = [this] (const juce::String& id, double v) -> std::optional<float>
    {
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (parameters.getParameter (id)))
            return p->getNormalisableRange().getRange().clipValue ((float) v);
        return std::nullopt;
    };

    double w = editorWidth, h = editorHeight;
    finiteAttribute (*xml, "editorWidth", w);
    finiteAttribute (*xml, "editorHeight", h);
    editorWidth = juce::jlimit (minEditorWidth, maxEditorWidth, (int) w);
    editorHeight = juce::jlimit (minEditorHeight, maxEditorHeight, (int) h);

    juce::ValueTree tree (parameters.state.getType());
    for (const auto* e : xml->getChildWithTagNameIterator ("PARAM"))
    {
        double v = 0.0;
        const auto id = e->getStringAttribute ("id");
        if (! finiteAttribute (*e, "value", v)) continue;   // missing or bad: the parameter keeps its default
        if (const auto clamped = clampToParameter (id, v))
            tree.appendChild (juce::ValueTree ("PARAM", { { "id", id }, { "value", *clamped } }), nullptr);
    }

    if (const auto* abXml = xml->getChildByName ("AB"))
    {
        for (auto slot : { vc::ABCompare::Slot::A, vc::ABCompare::Slot::B })
        {
            vc::ABCompare::Values values;
            if (const auto* t = abXml->getChildByName (slot == vc::ABCompare::Slot::A ? "A" : "B"))
            {
                for (int i = 0; i < t->getNumAttributes(); ++i)
                {
                    double v = 0.0;
                    const auto id = t->getAttributeName (i);
                    if (finiteAttribute (*t, id, v))
                        if (const auto clamped = clampToParameter (id, v))
                            values[id.toStdString()] = *clamped;
                }
            }
            ab.setStored (slot, std::move (values));
        }
        ab.setActive (abXml->getStringAttribute ("active") == "B" ? vc::ABCompare::Slot::B : vc::ABCompare::Slot::A);
    }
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
