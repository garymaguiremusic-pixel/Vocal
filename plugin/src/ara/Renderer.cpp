#include "Renderer.h"

#include <cmath>

namespace vocal
{
std::shared_ptr<const vc::AudioBuffer> renderModification (const SourceData& source,
                                                           const vc::EditDocument& edits,
                                                           const std::function<bool()>& shouldCancel)
{
    auto out = std::make_shared<vc::AudioBuffer> (*source.audio);   // originals are never touched

    const float gain = std::pow (10.0f, edits.cleanup.outputGainDb / 20.0f);
    for (auto& ch : out->channels)
    {
        if (shouldCancel()) return nullptr;
        for (auto& s : ch) s *= gain;
    }
    return out;
}
} // namespace vocal
