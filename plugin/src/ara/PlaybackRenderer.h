#pragma once

#include "DocumentController.h"

namespace vocal
{
/** Plays processed takes. processBlock only copies from immutable snapshots:
    no allocation, no blocking locks, no IO. */
class PlaybackRenderer final : public juce::ARAPlaybackRenderer
{
public:
    PlaybackRenderer (ARA::PlugIn::DocumentController* dc, ProcessingLock& lock)
        : juce::ARAPlaybackRenderer (dc), processingLock (lock) {}

    void prepareToPlay (double sampleRate, int maxBlock, int numChannels,
                        juce::AudioProcessor::ProcessingPrecision, AlwaysNonRealtime) override;
    void releaseResources() override {}

    bool processBlock (juce::AudioBuffer<float>& buffer,
                       juce::AudioProcessor::Realtime realtime,
                       const juce::AudioPlayHead::PositionInfo& positionInfo) noexcept override;

    using juce::ARAPlaybackRenderer::processBlock;

    /** Delta listen: play what the clean-up and restoration removed (any thread). */
    void setDelta (bool on) noexcept { deltaWanted.store (on, std::memory_order_relaxed); }

private:
    /** Offline bounce only: wait until regions in this block are rendered. */
    void waitForRenders (juce::Range<juce::int64> blockRange);

    ProcessingLock& processingLock;
    int offlineWaitBudgetMs = 0;
    double sampleRate = 48000.0;
    int maximumSamplesPerBlock = 0;
    int numChannels = 2;

    // Delta listen: crossfade of 10 ms between processed and delta output.
    std::atomic<bool> deltaWanted { false };
    float deltaMix = 0.0f;
    std::vector<float> deltaRamp, deltaScratch;   // sized in prepareToPlay
};
} // namespace vocal
