#pragma once

#include <cstddef>
#include <cmath>
#include <vector>

namespace vc
{
/** Non-interleaved multichannel float audio, owned. Used for whole takes
    (offline) and never resized on the audio thread. */
struct AudioBuffer
{
    double sampleRate = 48000.0;
    std::vector<std::vector<float>> channels;

    AudioBuffer() = default;
    AudioBuffer (std::size_t numChannels, std::size_t numSamples, double rate)
        : sampleRate (rate), channels (numChannels, std::vector<float> (numSamples, 0.0f)) {}

    std::size_t numChannels() const noexcept { return channels.size(); }
    std::size_t numSamples() const noexcept  { return channels.empty() ? 0 : channels[0].size(); }

    /** Replaces NaN and infinite samples with silence (a damaged file or a
        broken plug-in upstream). Returns how many were replaced. */
    std::size_t sanitize() noexcept
    {
        std::size_t replaced = 0;
        for (auto& ch : channels)
            for (auto& x : ch)
                if (! std::isfinite (x)) { x = 0.0f; ++replaced; }
        return replaced;
    }

    /** Average of all channels: analysis always runs on a mono sum. */
    std::vector<float> mixToMono() const
    {
        std::vector<float> mono (numSamples(), 0.0f);
        if (channels.empty()) return mono;
        const float g = 1.0f / static_cast<float> (channels.size());
        for (const auto& ch : channels)
            for (std::size_t i = 0; i < mono.size(); ++i)
                mono[i] += ch[i] * g;
        return mono;
    }
};
} // namespace vc
