#include "vocalcore/render/TakeRenderer.h"
#include "vocalcore/cleanup/Cleanup.h"
#include "vocalcore/level/Leveler.h"
#include "vocalcore/spectral/Spectral.h"
#include "vocalcore/restore/Restoration.h"

#include <algorithm>
#include <cmath>

namespace vc::render
{
LinearGain LinearGain::from (const GainCurve& curve, float offsetDb)
{
    LinearGain g;
    g.hopSamples = curve.hopSamples;
    g.constant = std::pow (10.0f, offsetDb / 20.0f);
    g.points.resize (curve.gainDb.size());
    for (std::size_t h = 0; h < g.points.size(); ++h)
        g.points[h] = std::pow (10.0f, (curve.gainDb[h] + offsetDb) / 20.0f);
    return g;
}

float LinearGain::at (std::int64_t i) const noexcept
{
    if (points.empty()) return constant;
    if (i <= 0) return points.front();
    const auto h = std::size_t (i / hopSamples);
    if (h + 1 >= points.size()) return points.back();
    return points[h] + (points[h + 1] - points[h]) * float (i - std::int64_t (h) * hopSamples) / float (hopSamples);
}

void applyGainCurve (AudioBuffer& audio, const GainCurve& curve, float offsetDb)
{
    const auto g = LinearGain::from (curve, offsetDb);
    for (auto& ch : audio.channels)
        for (std::size_t i = 0; i < ch.size(); ++i)
            ch[i] *= g.at (std::int64_t (i));
}

void renderDelta (const AudioBuffer& original, const AudioBuffer& processed, const LinearGain& gain,
                  std::size_t channel, std::int64_t start, int count, float* out) noexcept
{
    const auto n = std::int64_t (std::min (original.numSamples(), processed.numSamples()));
    const auto& o = original.channels[std::min (channel, original.numChannels() - 1)];
    const auto& p = processed.channels[std::min (channel, processed.numChannels() - 1)];
    for (int i = 0; i < count; ++i)
    {
        const auto t = start + i;
        if (t < 0 || t >= n) { out[i] = 0.0f; continue; }
        const float g = gain.at (t);
        out[i] = o[std::size_t (t)] - (g > 1e-6f ? p[std::size_t (t)] / g : 0.0f);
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
