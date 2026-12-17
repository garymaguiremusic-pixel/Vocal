#pragma once

#include "Models.h"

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
    using juce::ARADocumentControllerSpecialisation::ARADocumentControllerSpecialisation;
    ~DocumentController() override;

    ProcessingLock processingLock;
    Engine& getEngine() noexcept { return engine; }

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

    Engine engine;   // declared after the base: destroyed (and joined) before ARA objects go away
};
} // namespace vocal
