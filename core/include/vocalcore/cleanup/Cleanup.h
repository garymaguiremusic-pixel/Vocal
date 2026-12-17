#pragma once

#include "vocalcore/AudioBuffer.h"
#include "vocalcore/EditDocument.h"
#include "vocalcore/analysis/AnalysisTypes.h"

#include <functional>
#include <limits>
#include <span>
#include <vector>

/** Event-based clean-up (M4): plosive high-pass, mouth-click repair, breath
    gain and split-band de-essing. Every module only touches the samples of
    its events plus short crossfades; the rest of the take is bit-identical. */
namespace vc::cleanup
{
/** One detected event with the processing the current edits give it. */
struct PlannedEvent
{
    std::size_t eventIndex = 0;      // index into AnalysisResult::events
    Event event;
    EventAction action = EventAction::Auto;
    int overrideIndex = -1;          // index into EditDocument::eventOverrides, or -1
    bool active = false;             // will be processed
    float amount = 0.0f;             // effective amount: plosive 0-2, click 1, breath/sibilance gain in dB
};

/** Minimum click strength repaired at a sensitivity (0-100 %). 0 % repairs
    nothing; 100 % repairs every recorded candidate. */
float clickThreshold (float sensitivityPercent, const AnalysisSettings& settings) noexcept;

/** Index of the override attached to an event (most overlap, same type), or -1. */
int findOverride (const Event& e, const std::vector<EventOverride>& overrides) noexcept;

/** Decides what happens to every event. Shared by the renderer and the editor
    so the markers always show what is rendered. */
std::vector<PlannedEvent> plan (const AnalysisResult& analysis, const EditDocument& edits);

/** Applies the plan to the audio in place. Returns false if cancelled. */
bool apply (AudioBuffer& audio, const AnalysisResult& analysis, const EditDocument& edits,
            const std::function<bool()>& cancel = {});

//==============================================================================
// Building blocks (public for tests).

/** Nearest sign change of x to pos within +-radius samples; pos if none. */
std::int64_t nearestZeroCrossing (std::span<const float> x, std::int64_t pos, std::int64_t radius) noexcept;

/** Replaces x[start, end) by a crossfade of forward and backward linear
    prediction from the surrounding audio (autoregressive interpolation). */
void interpolateGap (std::span<float> x, std::int64_t start, std::int64_t end, double sampleRate);

/** Pre-allocated memory for the real-time interpolateGap. */
struct GapScratch
{
    void prepare (std::size_t maxContext, std::size_t maxGap, int maxOrder);
    std::size_t maxContext = 0, maxGap = 0;
    int maxOrder = 0;
    std::vector<float> win, ext, reversed, backward;
    std::vector<double> a, r, tmp;
};

/** interpolateGap without allocating (real-time safe). Context is limited to
    scratch.maxContext on each side and the order to scratch.maxOrder; gaps
    longer than scratch.maxGap are left alone (returns false). */
bool interpolateGap (std::span<float> x, std::int64_t start, std::int64_t end, double sampleRate, GapScratch& scratch) noexcept;

/** Zero-phase (forward-backward) 2nd-order Butterworth filter of x into out. */
void zeroPhaseHighPass (std::span<const float> x, std::span<float> out, double sampleRate, double cutoffHz);
void zeroPhaseLowPass (std::span<const float> x, std::span<float> out, double sampleRate, double cutoffHz);

/** Raised-cosine weight: 0 outside [a - fadeIn, b + fadeOut], 1 inside [a, b]. */
float fadeWeight (std::int64_t i, std::int64_t a, std::int64_t b, std::int64_t fadeIn, std::int64_t fadeOut) noexcept;

/** Crossover frequency of the de-esser bands. */
inline constexpr double kDeEssCrossoverHz = 4000.0;
} // namespace vc::cleanup
