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

private:
    /** Offline bounce only: wait until regions in this block are rendered. */
    void waitForRenders (juce::Range<juce::int64> blockRange);

    ProcessingLock& processingLock;
    int offlineWaitBudgetMs = 0;
    double sampleRate = 48000.0;
    int maximumSamplesPerBlock = 0;
    int numChannels = 2;
};
} // namespace vocal
