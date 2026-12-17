#include "Renderer.h"

#include "vocalcore/render/TakeRenderer.h"

namespace vocal
{
std::unique_ptr<RenderedData> renderModification (const SourceData& source,
                                                  const vc::EditDocument& edits,
                                                  const std::function<bool()>& shouldCancel)
{
    if (source.audio == nullptr || source.analysis == nullptr)
        return nullptr;

    auto result = vc::render::renderTake (*source.audio, *source.analysis, edits, shouldCancel);
    if (! result)
        return nullptr;

    auto out = std::make_unique<RenderedData>();
    out->peaks = std::make_shared<const Peaks> (computePeaks (result->audio));
    out->audio = std::make_shared<const vc::AudioBuffer> (std::move (result->audio));
    out->finalGain = std::make_shared<const vc::GainCurve> (std::move (result->finalGain));
    out->automaticGain = std::make_shared<const vc::GainCurve> (std::move (result->automaticGain));
    return out;
}
} // namespace vocal
