#pragma once

#include "vocalcore/AudioBuffer.h"
#include "vocalcore/EditDocument.h"
#include "vocalcore/analysis/AnalysisTypes.h"
#include "vocalcore/level/GainCurve.h"

#include <functional>
#include <optional>

namespace vc::render
{
struct RenderOutput
{
    AudioBuffer audio;      // processed take
    GainCurve finalGain;    // leveler gain actually applied (for the editor view)
    GainCurve automaticGain;// before user overrides (for the editor view)
};

/** Applies an edit document to the original take. The original is never
    modified. Returns nothing if cancel() turned true part-way through.
    Processing order: de-reverb/isolation -> event clean-up -> spectral edits -> leveler gain -> output gain. */
std::optional<RenderOutput> renderTake (const AudioBuffer& original,
                                        const AnalysisResult& analysis,
                                        const EditDocument& edits,
                                        const std::function<bool()>& cancel = {});

/** Multiplies every channel by the curve (interpolated per sample) plus a
    constant offset in dB. */
void applyGainCurve (AudioBuffer& audio, const GainCurve& curve, float offsetDb = 0.0f);

/** The gain applyGainCurve uses, as linear values per control point with
    linear interpolation between them. Lookups are real-time safe. */
struct LinearGain
{
    int hopSamples = 240;
    std::vector<float> points;   // empty: constant `constant`
    float constant = 1.0f;

    static LinearGain from (const GainCurve& curve, float offsetDb);
    float at (std::int64_t sample) const noexcept;
};

/** Delta listen: what the clean-up and restoration removed from one
    channel over [start, start + count), i.e. original minus the processed
    take with the leveler and output gain divided back out. The original
    and processed takes must be the same length. Real-time safe. */
void renderDelta (const AudioBuffer& original, const AudioBuffer& processed, const LinearGain& gain,
                  std::size_t channel, std::int64_t start, int count, float* out) noexcept;
} // namespace vc::render
