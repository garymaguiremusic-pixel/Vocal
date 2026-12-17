#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/dsp/KWeighting.h"

#include <algorithm>
#include <cmath>

namespace vc::analysis
{
namespace
{
    /** Centred moving average of kMeanSquare over `width` hops, in LUFS. */
    std::vector<float> centredLufs (const std::vector<float>& kms, std::size_t width)
    {
        std::vector<double> prefix (kms.size() + 1, 0.0);
        for (std::size_t i = 0; i < kms.size(); ++i) prefix[i + 1] = prefix[i] + kms[i];

        std::vector<float> out (kms.size());
        for (std::size_t i = 0; i < kms.size(); ++i)
        {
            const std::size_t a = i >= width / 2 ? i - width / 2 : 0;
            const std::size_t b = std::min (kms.size(), i + width / 2 + 1);
            out[i] = float (dsp::meanSquareToLufs ((prefix[b] - prefix[a]) / double (b - a)));
        }
        return out;
    }
}

void computeLoudness (std::span<const float> x, double sr, AnalysisResult& r)
{
    auto& kms = r.frames.kMeanSquare;
    const auto hop = std::size_t (r.frames.hopSamples);
    kms.assign (r.frames.size(), 0.0f);

    dsp::KWeighting k (sr);
    for (std::size_t h = 0; h < kms.size(); ++h)
    {
        double sum = 0;
        const std::size_t a = h * hop, b = std::min (x.size(), a + hop);
        for (std::size_t i = a; i < b; ++i)
        {
            const double y = k.process (x[i]);
            sum += y * y;
        }
        kms[h] = b > a ? float (sum / double (b - a)) : 0.0f;
    }

    const double hopSeconds = double (hop) / sr;
    r.momentaryLufs = centredLufs (kms, std::max<std::size_t> (1, std::size_t (0.4 / hopSeconds)));
    r.shortTermLufs = centredLufs (kms, std::max<std::size_t> (1, std::size_t (3.0 / hopSeconds)));

    // Integrated loudness, BS.1770-4: 400 ms blocks with 75 % overlap, absolute
    // gate at -70 LUFS, relative gate 10 LU below the absolute-gated mean.
    const std::size_t block = std::max<std::size_t> (1, std::size_t (0.4 / hopSeconds));
    const std::size_t step = std::max<std::size_t> (1, block / 4);
    std::vector<double> blocks;
    for (std::size_t s = 0; s + block <= kms.size(); s += step)
    {
        double m = 0;
        for (std::size_t i = s; i < s + block; ++i) m += kms[i];
        blocks.push_back (m / double (block));
    }

    auto gatedMean = [&] (double gateLufs)
    {
        double sum = 0; std::size_t n = 0;
        for (double b : blocks) if (dsp::meanSquareToLufs (b) > gateLufs) { sum += b; ++n; }
        return n ? sum / double (n) : 0.0;
    };
    const double abs = gatedMean (-70.0);
    r.integratedLufs = abs > 0 ? float (dsp::meanSquareToLufs (gatedMean (dsp::meanSquareToLufs (abs) - 10.0))) : -200.0f;
}

float spanLoudness (const AnalysisResult& r, std::int64_t start, std::int64_t end, bool excludeEvents)
{
    const auto& kms = r.frames.kMeanSquare;
    if (kms.empty() || end <= start) return -200.0f;

    const auto hop = r.frames.hopSamples;
    const auto h0 = std::size_t (std::max<std::int64_t> (0, start / hop));
    const auto h1 = std::min (kms.size(), std::size_t ((end + hop - 1) / hop));

    std::vector<char> masked (h1 > h0 ? h1 - h0 : 0, 0);
    if (excludeEvents)
        for (const auto& e : r.events)
        {
            if (e.end <= start || e.start >= end || e.type == EventType::Click) continue;   // clicks are too short to matter
            const auto a = std::max (h0, std::size_t (std::max<std::int64_t> (0, e.start / hop)));
            const auto b = std::min (h1, std::size_t ((e.end + hop - 1) / hop));
            for (auto h = a; h < b; ++h) masked[h - h0] = 1;
        }

    double sum = 0; std::size_t n = 0;
    for (auto h = h0; h < h1; ++h)
        if (! masked[h - h0]) { sum += kms[h]; ++n; }
    return n ? float (dsp::meanSquareToLufs (sum / double (n))) : -200.0f;
}
} // namespace vc::analysis
