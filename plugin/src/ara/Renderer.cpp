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

    const auto started = juce::Time::getMillisecondCounterHiRes();
    auto result = vc::render::renderTake (*source.audio, *source.analysis, edits, shouldCancel);
    if (! result)
        return nullptr;

    auto out = std::make_unique<RenderedData>();
    out->peaks = std::make_shared<const Peaks> (computePeaks (result->audio));
    out->spectrogram = std::make_shared<const vc::spectral::Spectrogram> (
        vc::spectral::computeSpectrogram (result->audio, 256, 40.0, shouldCancel));
    if (shouldCancel && shouldCancel())
        return nullptr;
    out->audio = std::make_shared<const vc::AudioBuffer> (std::move (result->audio));
    out->finalGain = std::make_shared<const vc::GainCurve> (std::move (result->finalGain));
    out->appliedGain = std::make_shared<const vc::render::LinearGain> (vc::render::LinearGain::from (result->finalGain, edits.cleanup.outputGainDb));
    out->original = source.audio;
    out->automaticGain = std::make_shared<const vc::GainCurve> (std::move (result->automaticGain));
    out->renderSeconds = (juce::Time::getMillisecondCounterHiRes() - started) / 1000.0;
    return out;
}
} // namespace vocal
