#pragma once

#include "GainCurve.h"
#include "vocalcore/EditDocument.h"
#include "vocalcore/analysis/AnalysisTypes.h"

#include <utility>

namespace vc::level
{
enum class Granularity { Phrase, Word, Syllable };

/** Speed 0-33 levels phrases, 34-66 words, 67-100 syllables. */
Granularity granularityForSpeed (float speedPercent) noexcept;

/** Smoothing time constant for the gain curve: 250 ms at speed 0 down to 10 ms at 100. */
double smoothingSecondsForSpeed (float speedPercent) noexcept;

/** The automatic curve, computed only from the shared analysis:
    - each phrase/word/syllable is moved toward the target loudness, keeping
      `preserve` % of its deviation from the take's typical loudness;
    - total gain is clamped to +/- range;
    - breaths, sibilants, plosives and non-voice gaps are never boosted;
    - smoothing runs forwards and backwards (zero phase), so gain changes start
      before a word, not after it: no lookahead lag. */
GainCurve automaticCurve (const AnalysisResult& analysis, const LevelerSettings& settings);

/** Applies overrides on top of the automatic curve, with 20 ms crossfades at
    their edges so drawn and automatic gain meet without a step. */
GainCurve finalCurve (const GainCurve& automatic, const std::vector<CurveOverride>& overrides);

//==============================================================================
// Edit operations. Each returns a new override list; overrides never overlap.

/** Draw: points are (sample, dB) along the mouse path, in any order. */
std::vector<CurveOverride> drawOverride (const std::vector<CurveOverride>& current, int hopSamples,
                                         std::vector<std::pair<std::int64_t, float>> points);

/** Lock: freeze the current final curve over [start, end). */
std::vector<CurveOverride> lockRange (const std::vector<CurveOverride>& current, const GainCurve& finalGain,
                                      std::int64_t start, std::int64_t end);

/** Reset: remove all overrides in [start, end), returning that span to automatic. */
std::vector<CurveOverride> resetRange (const std::vector<CurveOverride>& current, int hopSamples,
                                       std::int64_t start, std::int64_t end);
} // namespace vc::level
