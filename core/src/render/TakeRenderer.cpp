#include "vocalcore/render/TakeRenderer.h"
#include "vocalcore/cleanup/Cleanup.h"
#include "vocalcore/level/Leveler.h"
#include "vocalcore/spectral/Spectral.h"
#include "vocalcore/restore/Restoration.h"

#include <cmath>

namespace vc::render
{
void applyGainCurve (AudioBuffer& audio, const GainCurve& curve, float offsetDb)
{
    const auto n = audio.numSamples();
    if (curve.gainDb.empty())
    {
        const float g = std::pow (10.0f, offsetDb / 20.0f);
        for (auto& ch : audio.channels) for (auto& s : ch) s *= g;
        return;
    }

    // Linear gain at each control point, then linear interpolation per sample.
    std::vector<float> lin (curve.gainDb.size());
    for (std::size_t h = 0; h < lin.size(); ++h)
        lin[h] = std::pow (10.0f, (curve.gainDb[h] + offsetDb) / 20.0f);

    const auto hop = std::size_t (curve.hopSamples);
    for (auto& ch : audio.channels)
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto h = i / hop;
            float g;
            if (h + 1 >= lin.size()) g = lin.back();
            else g = lin[h] + (lin[h + 1] - lin[h]) * float (i - h * hop) / float (hop);
            ch[i] *= g;
        }
}

std::optional<RenderOutput> renderTake (const AudioBuffer& original,
                                        const AnalysisResult& analysis,
                                        const EditDocument& edits,
                                        const std::function<bool()>& cancel)
{
    auto cancelled = [&] { return cancel && cancel(); };

    RenderOutput out;
    out.audio = original;   // copy: the original stays untouched
    if (cancelled()) return std::nullopt;

    if (! restore::apply (out.audio, analysis, edits.restore, cancel)) return std::nullopt;
    if (! cleanup::apply (out.audio, analysis, edits, cancel)) return std::nullopt;
    if (! spectral::apply (out.audio, edits.spectralEdits, cancel)) return std::nullopt;

    out.automaticGain = level::automaticCurve (analysis, edits.leveler);
    out.finalGain = level::finalCurve (out.automaticGain, edits.gainOverrides);
    if (cancelled()) return std::nullopt;

    applyGainCurve (out.audio, out.finalGain, edits.cleanup.outputGainDb);
    if (cancelled()) return std::nullopt;
    return out;
}
} // namespace vc::render
