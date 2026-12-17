#include "DocumentController.h"
#include "PlaybackRenderer.h"

#include "vocalcore/Archive.h"

namespace vocal
{
DocumentController::DocumentController (const ARA::PlugIn::PlugInEntry* entry,
                                        const ARA::ARADocumentControllerHostInstance* instance)
    : juce::ARADocumentControllerSpecialisation (entry, instance)
{
}

DocumentController::~DocumentController()
{
    stopTimer();
}

void DocumentController::willBeginEditing (juce::ARADocument*)
{
    processingLock.beginEdit();
}

void DocumentController::didEndEditing (juce::ARADocument* document)
{
    processingLock.endEdit();

    // The graph is consistent again: start loading any new or changed takes.
    for (auto* src : document->getAudioSources<VocalAudioSource>())
        src->model->requestLoadIfNeeded();

    if (! isTimerRunning())
        startTimer (500);
}

juce::ARAAudioSource* DocumentController::doCreateAudioSource (juce::ARADocument* doc, ARA::ARAAudioSourceHostRef ref) noexcept
{
    auto* source = new VocalAudioSource (doc, ref, engine);

    // When new source data arrives, every modification of that take re-renders.
    source->model->onDataChanged = [source]
    {
        for (auto* mod : source->getAudioModifications<VocalAudioModification>())
            mod->model->requestRender();
    };
    return source;
}

juce::ARAAudioModification* DocumentController::doCreateAudioModification (juce::ARAAudioSource* source,
                                                                          ARA::ARAAudioModificationHostRef ref,
                                                                          const juce::ARAAudioModification* toClone) noexcept
{
    auto* mod = new VocalAudioModification (static_cast<VocalAudioSource*> (source), ref,
                                            static_cast<const VocalAudioModification*> (toClone), engine);
    mod->model->requestRender (false);   // no-op until the source has loaded
    takes[mod->model->getId()] = mod->model;
    return mod;
}

juce::ARAPlaybackRenderer* DocumentController::doCreatePlaybackRenderer() noexcept
{
    return new PlaybackRenderer (getDocumentController(), processingLock);
}

//==============================================================================
bool DocumentController::doStoreObjectsToStream (juce::ARAOutputStream& output, const juce::ARAStoreObjectsFilter* filter) noexcept
{
    auto* archiving = getDocumentController()->getHostArchivingController();
    const auto mods = filter->getAudioModificationsToStore<VocalAudioModification>();

    std::vector<vc::Archive::Entry> entries;
    entries.reserve (mods.size());
    for (size_t i = 0; i < mods.size(); ++i)
    {
        entries.emplace_back (mods[i]->getPersistentID(), mods[i]->model->getEdits());
        archiving->notifyDocumentArchivingProgress ((float) i / (float) juce::jmax<size_t> (1, mods.size()));
    }

    const auto bytes = vc::Archive::encode (entries);
    const bool ok = output.writeInt64 ((juce::int64) bytes.size())
                 && output.write (bytes.data(), bytes.size());
    archiving->notifyDocumentArchivingProgress (1.0f);
    return ok;
}

bool DocumentController::doRestoreObjectsFromStream (juce::ARAInputStream& input, const juce::ARARestoreObjectsFilter* filter) noexcept
{
    auto* archiving = getDocumentController()->getHostArchivingController();
    const auto size = input.readInt64();
    if (input.failed() || size < 0 || size > (1ll << 30))
        return false;

    std::vector<std::uint8_t> bytes ((size_t) size);
    if (input.read (bytes.data(), (int) size) != (int) size || input.failed())
        return false;

    const auto entries = vc::Archive::decode (bytes);
    if (! entries)
        return false;

    for (size_t i = 0; i < entries->size(); ++i)
    {
        const auto& [id, doc] = (*entries)[i];
        // Restoring from an archive must not notify the host of content changes.
        if (auto* mod = filter->getAudioModificationToRestoreStateWithID<VocalAudioModification> (id.c_str()))
            mod->model->setEdits (doc, false);
        archiving->notifyDocumentUnarchivingProgress ((float) i / (float) juce::jmax<size_t> (1, entries->size()));
    }
    archiving->notifyDocumentUnarchivingProgress (1.0f);
    return true;
}

//==============================================================================
void DocumentController::applyEdit (const std::vector<std::shared_ptr<ModificationModel>>& targets,
                                    const std::function<void (vc::EditDocument&)>& change,
                                    const juce::String& label, std::uint64_t mergeKey)
{
    JUCE_ASSERT_MESSAGE_THREAD
    vc::EditStep step;
    step.label = label.toStdString();
    step.mergeKey = mergeKey;
    step.time = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    for (const auto& model : targets)
    {
        if (model == nullptr || ! model->isAlive()) continue;
        takes[model->getId()] = model;
        auto before = model->getEdits();
        auto after = before;
        change (after);
        model->setEdits (after);
        step.changes.push_back ({ model->getId(), std::move (before), std::move (after) });
    }
    if (history.record (std::move (step)))
        ++historyRevision;
}

void DocumentController::apply (const std::vector<std::pair<std::uint64_t, vc::EditDocument>>& docs)
{
    for (const auto& [id, doc] : docs)
        if (auto it = takes.find (id); it != takes.end())
            if (auto model = it->second.lock(); model != nullptr && model->isAlive())
                model->setEdits (doc);
    ++historyRevision;
}

bool DocumentController::undo()
{
    purgeDeletedTakes();
    const auto* step = history.undo();
    if (step == nullptr) return false;
    std::vector<std::pair<std::uint64_t, vc::EditDocument>> docs;
    for (const auto& c : step->changes) docs.emplace_back (c.takeId, c.before);
    apply (docs);
    return true;
}

bool DocumentController::redo()
{
    purgeDeletedTakes();
    const auto* step = history.redo();
    if (step == nullptr) return false;
    std::vector<std::pair<std::uint64_t, vc::EditDocument>> docs;
    for (const auto& c : step->changes) docs.emplace_back (c.takeId, c.after);
    apply (docs);
    return true;
}

void DocumentController::jumpTo (std::size_t position)
{
    purgeDeletedTakes();
    apply (history.jumpTo (position));
}

const vc::EditHistory& DocumentController::getHistory()
{
    purgeDeletedTakes();
    return history;
}

void DocumentController::purgeDeletedTakes()
{
    for (auto it = takes.begin(); it != takes.end();)
    {
        const auto model = it->second.lock();
        if (model == nullptr || ! model->isAlive())
        {
            history.forgetTake (it->first);
            it = takes.erase (it);
        }
        else
            ++it;
    }
}

//==============================================================================
void DocumentController::forEachModification (const std::function<void (VocalAudioModification&)>& fn)
{
    auto* doc = getDocument();
    if (doc == nullptr) return;
    for (auto* src : doc->getAudioSources<VocalAudioSource>())
        for (auto* mod : src->getAudioModifications<VocalAudioModification>())
            fn (*mod);
}

void DocumentController::timerCallback()
{
    forEachModification ([] (VocalAudioModification& m) { m.model->collectGarbage(); });
}
} // namespace vocal
