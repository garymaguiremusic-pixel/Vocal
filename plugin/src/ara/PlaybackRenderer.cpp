#include "PlaybackRenderer.h"

namespace vocal
{
void PlaybackRenderer::prepareToPlay (double rate, int maxBlock, int channels,
                                      juce::AudioProcessor::ProcessingPrecision, AlwaysNonRealtime)
{
    sampleRate = rate;
    maximumSamplesPerBlock = maxBlock;
    numChannels = channels;
    offlineWaitBudgetMs = 60000;   // per prepare: a stuck take can delay a bounce, never hang it
}

void PlaybackRenderer::waitForRenders (juce::Range<juce::int64> blockRange)
{
    while (offlineWaitBudgetMs > 0)
    {
        bool ready = true;
        {
            const auto lock = processingLock.tryRead();
            if (! lock.isLocked())
                ready = false;
            else
                for (auto* region : getPlaybackRegions())
                    if (! blockRange.getIntersectionWith (region->getSampleRange (sampleRate, juce::ARAPlaybackRegion::IncludeHeadAndTail::no)).isEmpty()
                        && ! region->getAudioModification<VocalAudioModification>()->model->isUpToDate())
                        ready = false;
        }   // the lock is released while we sleep, so edit cycles are never blocked

        if (ready)
            return;
        juce::Thread::sleep (5);
        offlineWaitBudgetMs -= 5;
    }
}

bool PlaybackRenderer::processBlock (juce::AudioBuffer<float>& buffer,
                                     juce::AudioProcessor::Realtime realtime,
                                     const juce::AudioPlayHead::PositionInfo& positionInfo) noexcept
{
    buffer.clear();

    // Offline bounces may block; real-time playback never does.
    if (realtime == juce::AudioProcessor::Realtime::no && positionInfo.getIsPlaying())
        waitForRenders (juce::Range<juce::int64>::withStartAndLength (positionInfo.getTimeInSamples().orFallback (0), buffer.getNumSamples()));

    const auto lock = processingLock.tryRead();
    if (! lock.isLocked())
        return true;   // host is editing the graph: output silence for this block

    if (! positionInfo.getIsPlaying())
        return true;

    const auto numSamples = buffer.getNumSamples();
    const auto blockStart = positionInfo.getTimeInSamples().orFallback (0);
    const auto blockRange = juce::Range<juce::int64>::withStartAndLength (blockStart, numSamples);
    bool success = true;

    for (auto* region : getPlaybackRegions())
    {
        const auto playbackRange = region->getSampleRange (sampleRate, juce::ARAPlaybackRegion::IncludeHeadAndTail::no);
        auto renderRange = blockRange.getIntersectionWith (playbackRange);
        if (renderRange.isEmpty())
            continue;

        const juce::Range<juce::int64> modRange { region->getStartInAudioModificationSamples(),
                                                  region->getEndInAudioModificationSamples() };
        const auto offset = modRange.getStart() - playbackRange.getStart();
        renderRange = renderRange.getIntersectionWith (modRange.movedToStartAt (playbackRange.getStart()));
        if (renderRange.isEmpty())
            continue;

        auto* mod = region->getAudioModification<VocalAudioModification>();
        vc::SnapshotSlot<RenderedData>::Reader snapshot (mod->model->rendered);

        if (! snapshot || snapshot->audio == nullptr)
        {
            success = false;   // still loading/analysing
            continue;
        }

        const auto& audio = *snapshot->audio;
        // v1 does not resample: takes must match the project rate (see README, known limitations).
        if (! juce::approximatelyEqual (audio.sampleRate, sampleRate) || audio.numChannels() == 0)
        {
            success = false;
            continue;
        }

        const auto srcLength = (juce::int64) audio.numSamples();
        const int startInBuffer = (int) (renderRange.getStart() - blockStart);
        const auto startInSource = renderRange.getStart() + offset;
        const int count = (int) juce::jlimit<juce::int64> (0, renderRange.getLength(), srcLength - startInSource);
        if (count <= 0 || startInSource < 0)
            continue;

        // Channel mapping: equal counts copy 1:1, mono takes feed every output,
        // and extra source channels are folded into the last output.
        const auto srcChannels = (int) audio.numChannels();
        for (int out = 0; out < buffer.getNumChannels(); ++out)
        {
            auto* dst = buffer.getWritePointer (out, startInBuffer);
            if (srcChannels == 1 || out < srcChannels)
            {
                const auto& src = audio.channels[(size_t) (srcChannels == 1 ? 0 : out)];
                juce::FloatVectorOperations::add (dst, src.data() + startInSource, count);
            }
        }
        for (int extra = buffer.getNumChannels(); extra < srcChannels && buffer.getNumChannels() > 0; ++extra)
        {
            const auto& src = audio.channels[(size_t) extra];
            juce::FloatVectorOperations::add (buffer.getWritePointer (buffer.getNumChannels() - 1, startInBuffer),
                                              src.data() + startInSource, count);
        }
    }
    return success;
}
} // namespace vocal
