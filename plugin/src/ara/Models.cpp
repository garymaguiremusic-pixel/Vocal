#include "Models.h"
#include "Renderer.h"

namespace vocal
{
Peaks computePeaks (const vc::AudioBuffer& audio)
{
    const auto mono = audio.mixToMono();
    Peaks peaks;
    peaks.reserve (mono.size() / kPeakBucket + 1);
    for (std::size_t i = 0; i < mono.size(); i += kPeakBucket)
    {
        const auto end = std::min (mono.size(), i + kPeakBucket);
        const auto [lo, hi] = std::minmax_element (mono.begin() + (std::ptrdiff_t) i, mono.begin() + (std::ptrdiff_t) end);
        peaks.emplace_back (*lo, *hi);
    }
    return peaks;
}

namespace
{
    /** Runs fn on the message thread if the object is still alive by then. */
    template <typename T, typename Fn>
    void callOnMessageThread (const std::shared_ptr<T>& obj, Fn&& fn)
    {
        juce::MessageManager::callAsync ([weak = std::weak_ptr<T> (obj), f = std::forward<Fn> (fn)]() mutable
        {
            if (auto strong = weak.lock())
                f (*strong);
        });
    }
}

//==============================================================================
Engine::Engine()
    : pool (juce::ThreadPoolOptions {}
                .withThreadName ("Vocal analysis")
                .withNumberOfThreads (juce::jlimit (1, 4, juce::SystemStats::getNumCpus() - 1))
                .withDesiredThreadPriority (juce::Thread::Priority::low))
{
}

Engine::~Engine()
{
    pool.removeAllJobs (true, 10000);
}


void Engine::run (std::function<void()> job)
{
    pool.addJob (std::move (job));
}

//==============================================================================
SourceModel::SourceModel (juce::ARAAudioSource& source, Engine& e)
    : araSource (source), engine (e)
{
    araSource.addListener (this);
}

SourceModel::~SourceModel()
{
    // Must have been shut down on the message thread while the ARA source was
    // alive: a background job may hold the last reference and run this destructor.
    jassert (isShutDown);
}

void SourceModel::shutdown()
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (isShutDown) return;
    isShutDown = true;
    wantedGeneration.store (0);              // makes any running job bail out
    {
        std::lock_guard<std::mutex> wait (jobMutex);
        reader.reset();
    }
    araSource.removeListener (this);
    onDataChanged = nullptr;
}

std::shared_ptr<const SourceData> SourceModel::getLatest() const
{
    std::lock_guard<std::mutex> lock (latestMutex);
    return latest;
}

void SourceModel::requestLoadIfNeeded()
{
    JUCE_ASSERT_MESSAGE_THREAD
    const auto generation = wantedGeneration.load();

    if (generation == 0 || jobQueued || loadedGeneration == generation)
        return;

    if (! araSource.isSampleAccessEnabled() || araSource.getSampleCount() <= 0)
        return;

    {
        // The previous reader may have been invalidated by a content change.
        std::lock_guard<std::mutex> wait (jobMutex);
        if (reader == nullptr || ! reader->isValid())
            reader = std::make_unique<juce::ARAAudioSourceReader> (&araSource);
    }

    jobQueued = true;
    engine.run ([weak = weak_from_this(), generation]
    {
        if (auto self = weak.lock())
            self->runLoadJob (generation);
    });
}

void SourceModel::runLoadJob (std::uint64_t generation)
{
    auto finish = [this] (bool ok, std::uint64_t gen)
    {
        callOnMessageThread (shared_from_this(), [ok, gen] (SourceModel& self)
        {
            self.jobQueued = false;
            if (ok)
            {
                self.loadedGeneration = gen;
                if (self.onDataChanged) self.onDataChanged();
            }
            self.requestLoadIfNeeded();   // content may have changed while we were busy
        });
    };

    std::unique_lock<std::mutex> lock (jobMutex);
    const auto started = juce::Time::getMillisecondCounterHiRes();

    if (reader == nullptr || ! reader->isValid() || wantedGeneration.load() != generation)
        return finish (false, generation);

    const auto numChannels = (int) reader->numChannels;
    const auto length = reader->lengthInSamples;
    auto buffer = std::make_shared<vc::AudioBuffer> ((std::size_t) numChannels, (std::size_t) length, reader->sampleRate);

    constexpr int chunk = 1 << 16;
    juce::AudioBuffer<float> temp (numChannels, chunk);

    for (juce::int64 pos = 0; pos < length; pos += chunk)
    {
        if (wantedGeneration.load() != generation)
            return finish (false, generation);

        const int n = (int) std::min<juce::int64> (chunk, length - pos);
        if (! reader->read (&temp, 0, n, pos, true, true))
            return finish (false, generation);   // sample access went away: retried when re-enabled

        for (int c = 0; c < numChannels; ++c)
            std::copy_n (temp.getReadPointer (c), n, buffer->channels[(std::size_t) c].begin() + pos);
    }

    if (const auto bad = buffer->sanitize(); bad > 0)
        DBG ("Vocal: replaced " << (int) bad << " non-finite samples in the source audio");

    // The single shared analysis pass. Progress goes to the host; a content
    // change or shutdown (wantedGeneration moves on) cancels it.
    araSource.notifyAnalysisProgressStarted();
    const auto analysis = engine.analysis().analyze (*buffer, {},
        { [this] (float p) { araSource.notifyAnalysisProgressUpdated (p); },
          [this, generation] { return wantedGeneration.load() != generation; } });
    araSource.notifyAnalysisProgressCompleted();
    lock.unlock();

    if (analysis == nullptr)
        return finish (false, generation);

    // New content replaces old: drop the old take's cached analysis.
    const auto previousHash = lastContentHash.exchange (analysis->contentHash);
    if (previousHash != 0 && previousHash != analysis->contentHash)
        engine.analysis().getCache().invalidateContent (previousHash);

    auto data = std::make_shared<SourceData>();
    data->peaks = computePeaks (*buffer);
    data->spectrogram = std::make_shared<const vc::spectral::Spectrogram> (
        vc::spectral::computeSpectrogram (*buffer, 256, 40.0, [this, generation] { return wantedGeneration.load() != generation; }));
    if (wantedGeneration.load() != generation)
        return finish (false, generation);
    data->audio = std::move (buffer);
    data->analysis = analysis;
    data->generation = generation;
    data->loadSeconds = (juce::Time::getMillisecondCounterHiRes() - started) / 1000.0;
    {
        std::lock_guard<std::mutex> l (latestMutex);
        latest = std::move (data);
    }
    finish (true, generation);
}

void SourceModel::doUpdateAudioSourceContent (juce::ARAAudioSource*, juce::ARAContentUpdateScopes scopes)
{
    if (scopes.affectSamples() && wantedGeneration.load() != 0)
    {
        wantedGeneration.fetch_add (1);
        requestLoadIfNeeded();
    }
}

void SourceModel::willEnableAudioSourceSamplesAccess (juce::ARAAudioSource*, bool) {}

void SourceModel::didEnableAudioSourceSamplesAccess (juce::ARAAudioSource*, bool enable)
{
    if (enable)
        requestLoadIfNeeded();
}

//==============================================================================
static std::uint64_t nextModelId()
{
    static std::atomic<std::uint64_t> counter { 0 };
    return ++counter;
}

ModificationModel::ModificationModel (juce::ARAAudioModification& mod, std::shared_ptr<SourceModel> src, Engine& e)
    : araModification (mod), id (nextModelId()), source (std::move (src)), engine (e)
{
}

vc::EditDocument ModificationModel::getEdits() const
{
    std::lock_guard<std::mutex> lock (editsMutex);
    return edits;
}

void ModificationModel::setEdits (const vc::EditDocument& doc, bool notifyHost)
{
    {
        std::lock_guard<std::mutex> lock (editsMutex);
        if (edits == doc) return;
        edits = doc;
    }
    requestRender (notifyHost);
}

void ModificationModel::requestRender (bool notifyHost)
{
    if (isShutDown.load())
        return;

    renderPending.store (true);
    const auto gen = wantedRender.fetch_add (1) + 1;
    engine.run ([weak = weak_from_this(), gen, notifyHost]
    {
        if (auto self = weak.lock())
            self->runRenderJob (gen, notifyHost);
    });
}

void ModificationModel::shutdown()
{
    isShutDown.store (true);
    std::lock_guard<std::mutex> wait (jobMutex);
}

void ModificationModel::runRenderJob (std::uint64_t gen, bool notifyHost)
{
    std::lock_guard<std::mutex> lock (jobMutex);

    // A newer request supersedes this one.
    if (isShutDown.load() || wantedRender.load() != gen)
        return;

    const auto sourceData = source->getLatest();
    if (sourceData == nullptr || sourceData->audio == nullptr)
        return;   // rendered again when the source finishes loading

    auto out = renderModification (*sourceData, getEdits(), [this, gen] { return isShutDown.load() || wantedRender.load() != gen; });
    if (out == nullptr)
        return;   // cancelled or superseded

    out->sourceGeneration = sourceData->generation;
    out->renderGeneration = gen;
    rendered.publish (std::move (out));

    if (wantedRender.load() == gen)
        renderPending.store (false);

    callOnMessageThread (shared_from_this(), [notifyHost] (ModificationModel& self) { self.didFinishRender (notifyHost); });
}

bool ModificationModel::isUpToDate() const noexcept
{
    if (renderPending.load())
        return false;
    vc::SnapshotSlot<RenderedData>::Reader r (rendered);
    return r && r->audio != nullptr && r->sourceGeneration == source->wantedContentGeneration();
}

void ModificationModel::didFinishRender (bool notifyHost)
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (isShutDown.load())
        return;

    const auto scope = juce::ARAContentUpdateScopes::samplesAreAffected();
    araModification.notifyContentChanged (scope, notifyHost);

    for (auto* region : araModification.getPlaybackRegions())
        region->notifyContentChanged (scope, notifyHost);
}
} // namespace vocal
