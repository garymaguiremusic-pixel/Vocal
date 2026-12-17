#pragma once

#include "Models.h"

#include "vocalcore/EditHistory.h"

#include <atomic>
#include <map>

namespace vocal
{
/** Lets the playback renderer skip a block, without waiting, while the host
    is inside an ARA edit cycle (objects may be added or destroyed then). */
class ProcessingLock
{
public:
    juce::ScopedTryReadLock tryRead() { return juce::ScopedTryReadLock { lock }; }
    void beginEdit() { lock.enterWrite(); }
    void endEdit()   { lock.exitWrite(); }
private:
    juce::ReadWriteLock lock;
};

class DocumentController final : public juce::ARADocumentControllerSpecialisation,
                                 private juce::Timer
{
public:
    // Out of line: MSVC cannot instantiate an inline constructor here, because
    // juce::Timer's TimerThread is only complete inside JUCE's own sources.
    DocumentController (const ARA::PlugIn::PlugInEntry* entry,
                        const ARA::ARADocumentControllerHostInstance* instance);
    ~DocumentController() override;

    ProcessingLock processingLock;
    Engine& getEngine() noexcept { return engine; }

    //==============================================================================
    // Undo history, shared by every plug-in instance and editor of the document.
    // Message thread only.

    /** Applies `change` to each take as one undo step (see vc::EditHistory
        for mergeKey). */
    void applyEdit (const std::vector<std::shared_ptr<ModificationModel>>& takes,
                    const std::function<void (vc::EditDocument&)>& change,
                    const juce::String& label, std::uint64_t mergeKey = 0);
    bool undo();
    bool redo();
    void jumpTo (std::size_t position);
    /** Ends a merging gesture (mouse up on a knob). */
    void closeGesture() { history.closeGesture(); }

    /** The history without takes that have since been deleted. */
    const vc::EditHistory& getHistory();

    /** Fires (asynchronously) after undo, redo, a jump or a new step. */
    /** Bumped on every history change (record, undo, redo, jump). Polled by
        the plug-in instances on their timers, which also works when a host
        binds them off the message thread. */
    std::uint64_t getHistoryRevision() const noexcept { return historyRevision.load(); }

protected:
    void willBeginEditing (juce::ARADocument*) override;
    void didEndEditing (juce::ARADocument*) override;

    juce::ARAAudioSource* doCreateAudioSource (juce::ARADocument*, ARA::ARAAudioSourceHostRef) noexcept override;
    juce::ARAAudioModification* doCreateAudioModification (juce::ARAAudioSource*,
                                                          ARA::ARAAudioModificationHostRef,
                                                          const juce::ARAAudioModification*) noexcept override;
    juce::ARAPlaybackRenderer* doCreatePlaybackRenderer() noexcept override;

    bool doRestoreObjectsFromStream (juce::ARAInputStream&, const juce::ARARestoreObjectsFilter*) noexcept override;
    bool doStoreObjectsToStream (juce::ARAOutputStream&, const juce::ARAStoreObjectsFilter*) noexcept override;

private:
    void timerCallback() override;
    void forEachModification (const std::function<void (VocalAudioModification&)>& fn);
    void purgeDeletedTakes();
    void apply (const std::vector<std::pair<std::uint64_t, vc::EditDocument>>& docs);

    vc::EditHistory history;
    std::atomic<std::uint64_t> historyRevision { 0 };
    std::map<std::uint64_t, std::weak_ptr<ModificationModel>> takes;   // every take ever created, by id

    Engine engine;   // declared after the base: destroyed (and joined) before ARA objects go away
    JUCE_DECLARE_NON_COPYABLE (DocumentController)
};
} // namespace vocal
