#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "vocalcore/AudioBuffer.h"
#include "vocalcore/EditDocument.h"
#include "vocalcore/SnapshotSlot.h"
#include "vocalcore/analysis/AnalysisEngine.h"
#include "vocalcore/level/GainCurve.h"
#include "vocalcore/render/TakeRenderer.h"
#include "vocalcore/spectral/Spectral.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

namespace vocal
{
class Engine;

/** Waveform overview for the editor: min/max of the mono mix per bucket. */
using Peaks = std::vector<std::pair<float, float>>;
inline constexpr int kPeakBucket = 64;
Peaks computePeaks (const vc::AudioBuffer& audio);

/** Everything we know about one take's original content. Immutable once published. */
struct SourceData
{
    std::shared_ptr<const vc::AudioBuffer> audio;         // original samples, never modified
    std::shared_ptr<const vc::AnalysisResult> analysis;   // the one shared analysis pass
    std::uint64_t generation = 0;                         // bumps whenever the host changes content
    double loadSeconds = 0.0;                             // reading + analysis + display data (reported in the UI)

    static constexpr int peakBucket = kPeakBucket;
    Peaks peaks;                                          // of the original
    std::shared_ptr<const vc::spectral::Spectrogram> spectrogram;   // of the original
};

/** The processed result for one audio modification. Immutable once published. */
struct RenderedData
{
    std::shared_ptr<const vc::AudioBuffer> audio;
    std::shared_ptr<const vc::GainCurve> finalGain;       // what the leveler applied
    std::shared_ptr<const vc::GainCurve> automaticGain;   // before user overrides
    std::shared_ptr<const Peaks> peaks;                   // of the processed audio
    std::shared_ptr<const vc::spectral::Spectrogram> spectrogram;   // of the processed audio
    std::shared_ptr<const vc::AudioBuffer> original;      // what was rendered from (delta listen)
    std::shared_ptr<const vc::render::LinearGain> appliedGain;   // leveler + output gain, linear (delta listen)
    std::uint64_t sourceGeneration = 0;
    std::uint64_t renderGeneration = 0;
    double renderSeconds = 0.0;                           // reported in the UI
};

//==============================================================================
/** Per ARA audio source: loads the samples on a background thread. */
class SourceModel final : public std::enable_shared_from_this<SourceModel>,
                          private juce::ARAAudioSourceListener
{
public:
    SourceModel (juce::ARAAudioSource& source, Engine& engine);
    ~SourceModel() override;

    juce::ARAAudioSource& getARASource() const noexcept { return araSource; }

    /** Message thread. (Re)loads if sample access is enabled and data is stale. */
    void requestLoadIfNeeded();

    /** Message thread. Cancels and waits for any running job. Call before the ARA object dies. */
    void shutdown();

    /** Any non-audio thread. */
    std::shared_ptr<const SourceData> getLatest() const;

    /** Message thread. Called by modifications to learn when new source data is ready. */
    std::function<void()> onDataChanged;

    /** Any thread. The content generation the source is (or will be) showing. */
    std::uint64_t wantedContentGeneration() const noexcept { return wantedGeneration.load(); }

private:
    friend class Engine;

    void runLoadJob (std::uint64_t generation);   // background thread

    // ARAAudioSourceListener
    void doUpdateAudioSourceContent (juce::ARAAudioSource*, juce::ARAContentUpdateScopes) override;
    void willEnableAudioSourceSamplesAccess (juce::ARAAudioSource*, bool enable) override;
    void didEnableAudioSourceSamplesAccess (juce::ARAAudioSource*, bool enable) override;

    juce::ARAAudioSource& araSource;
    Engine& engine;

    std::unique_ptr<juce::ARAAudioSourceReader> reader;   // created/destroyed on the message thread
    std::mutex jobMutex;                                   // held by the job while it reads
    std::atomic<std::uint64_t> wantedGeneration { 1 };
    std::uint64_t loadedGeneration = 0;                    // message thread only
    bool jobQueued = false;                                // message thread only
    bool isShutDown = false;                               // message thread only

    mutable std::mutex latestMutex;
    std::shared_ptr<const SourceData> latest;
    std::atomic<std::uint64_t> lastContentHash { 0 };
};

//==============================================================================
/** Per ARA audio modification: the user's edits and the rendered output. */
class ModificationModel final : public std::enable_shared_from_this<ModificationModel>
{
public:
    ModificationModel (juce::ARAAudioModification& mod, std::shared_ptr<SourceModel> source, Engine& engine);

    juce::ARAAudioModification& getARAModification() const noexcept { return araModification; }

    /** Unique for the life of the process (undo history key). */
    std::uint64_t getId() const noexcept { return id; }
    SourceModel& getSource() const noexcept { return *source; }

    /** Thread-safe copy of the edit document. */
    vc::EditDocument getEdits() const;

    /** Message thread. Replaces the edits and re-renders. */
    void setEdits (const vc::EditDocument& doc, bool notifyHost = true);

    /** Message thread. Re-render from current edits and source data. */
    void requestRender (bool notifyHost = true);

    void shutdown();
    bool isAlive() const noexcept { return ! isShutDown.load(); }

    /** True when the published render matches the latest edits and source
        content. Safe on the audio thread (used to wait during offline bounces). */
    bool isUpToDate() const noexcept;

    /** Audio thread reads this with SnapshotSlot::Reader. */
    vc::SnapshotSlot<RenderedData> rendered;

    void collectGarbage() { rendered.collectGarbage(); }

private:
    void runRenderJob (std::uint64_t renderGeneration, bool notifyHost);   // background thread
    void didFinishRender (bool notifyHost);                                // message thread

    juce::ARAAudioModification& araModification;
    const std::uint64_t id;
    std::shared_ptr<SourceModel> source;
    Engine& engine;

    mutable std::mutex editsMutex;
    vc::EditDocument edits;

    std::mutex jobMutex;
    std::atomic<std::uint64_t> wantedRender { 0 };
    std::atomic<bool> isShutDown { false };
    std::atomic<bool> renderPending { false };
};

//==============================================================================
/** ARA model subclasses that own our models. */
class VocalAudioSource final : public juce::ARAAudioSource
{
public:
    VocalAudioSource (juce::ARADocument* doc, ARA::ARAAudioSourceHostRef ref, Engine& engine)
        : juce::ARAAudioSource (doc, ref), model (std::make_shared<SourceModel> (*this, engine)) {}

    // ARA destroys objects on the message thread: stop background work while we still exist.
    ~VocalAudioSource() override { model->shutdown(); }

    std::shared_ptr<SourceModel> model;
};

class VocalAudioModification final : public juce::ARAAudioModification
{
public:
    VocalAudioModification (VocalAudioSource* src,
                            ARA::ARAAudioModificationHostRef ref,
                            const VocalAudioModification* toClone,
                            Engine& engine)
        : juce::ARAAudioModification (src, ref, toClone),
          model (std::make_shared<ModificationModel> (*this, src->model, engine))
    {
        if (toClone != nullptr)
            model->setEdits (toClone->model->getEdits(), false);
    }

    ~VocalAudioModification() override { model->shutdown(); }

    std::shared_ptr<ModificationModel> model;
};

//==============================================================================
/** Background worker pool shared by one document controller. */
class Engine
{
public:
    Engine();
    ~Engine();

    void run (std::function<void()> job);

    /** One analysis engine (and cache) shared by every take in the document. */
    vc::AnalysisEngine& analysis() noexcept { return analysisEngine; }

private:
    vc::AnalysisEngine analysisEngine;
    juce::ThreadPool pool;   // declared last: destroyed (joined) first
};
} // namespace vocal
