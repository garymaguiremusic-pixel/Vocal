#pragma once

#include "vocalcore/analysis/AnalysisTypes.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace vc::analysis
{
inline std::size_t hopsFor (double seconds, double sr, int hop)
{
    return std::max<std::size_t> (1, std::size_t (std::lround (seconds * sr / hop)));
}

/** Marks hops overlapping [start, end). */
inline void markSpan (std::vector<char>& mask, std::int64_t start, std::int64_t end, int hop)
{
    const auto a = std::size_t (std::max<std::int64_t> (0, start / hop));
    const auto b = std::min (mask.size(), std::size_t ((end + hop - 1) / hop));
    for (auto h = a; h < b; ++h) mask[h] = 1;
}

/** Runs of set hops -> regions. Gaps up to maxGap hops are bridged, then runs
    shorter than minLen hops are dropped. */
inline std::vector<Region> maskToRegions (const std::vector<char>& mask, int hop, std::size_t minLen,
                                          std::size_t maxGap, std::int64_t numSamples)
{
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    for (std::size_t h = 0; h < mask.size();)
    {
        if (! mask[h]) { ++h; continue; }
        auto e = h;
        while (e < mask.size() && mask[e]) ++e;
        if (! runs.empty() && h - runs.back().second <= maxGap) runs.back().second = e;
        else runs.emplace_back (h, e);
        h = e;
    }

    std::vector<Region> out;
    for (auto [a, b] : runs)
        if (b - a >= minLen)
            out.push_back ({ std::int64_t (a) * hop, std::min (numSamples, std::int64_t (b) * hop), -200.0f });
    return out;
}

/** Local minima of env in [h0, h1) that sit at least depthDb below the highest
    point within `reach` hops on both sides, at least minSpacing apart. */
inline std::vector<std::size_t> findDips (const std::vector<float>& env, std::size_t h0, std::size_t h1,
                                          float depthDb, std::size_t reach, std::size_t minSpacing)
{
    std::vector<std::size_t> cuts;
    for (auto h = h0 + 1; h + 1 < h1; ++h)
    {
        if (! (env[h] <= env[h - 1] && env[h] < env[h + 1])) continue;
        float left = env[h], right = env[h];
        for (auto k = (h > h0 + reach ? h - reach : h0); k < h; ++k) left = std::max (left, env[k]);
        for (auto k = h + 1; k < std::min (h1, h + reach + 1); ++k) right = std::max (right, env[k]);
        if (left - env[h] >= depthDb && right - env[h] >= depthDb
            && (cuts.empty() || h - cuts.back() >= minSpacing))
            cuts.push_back (h);
    }
    return cuts;
}

/** Splits [h0, h1) at the cut hops; pieces shorter than minLen join their neighbour. */
inline std::vector<Region> cutsToRegions (std::size_t h0, std::size_t h1, const std::vector<std::size_t>& cuts,
                                          int hop, std::size_t minLen, std::int64_t numSamples)
{
    std::vector<std::size_t> edges { h0 };
    for (auto c : cuts)
        if (c > edges.back() && c < h1) edges.push_back (c);
    edges.push_back (h1);

    std::vector<Region> out;
    for (std::size_t i = 0; i + 1 < edges.size(); ++i)
    {
        const auto a = edges[i], b = edges[i + 1];
        if (! out.empty() && b - a < minLen)
        {
            out.back().end = std::min (numSamples, std::int64_t (b) * hop);
            continue;
        }
        out.push_back ({ std::int64_t (a) * hop, std::min (numSamples, std::int64_t (b) * hop), -200.0f });
    }
    // A short first piece merges forward.
    if (out.size() > 1 && std::size_t ((out[0].end - out[0].start) / hop) < minLen)
    {
        out[1].start = out[0].start;
        out.erase (out.begin());
    }
    return out;
}
} // namespace vc::analysis
