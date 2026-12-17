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
} // namespace vc::render
