#pragma once

#include <cstdint>
#include <vector>

namespace vc
{
/** Gain in dB at a fixed control rate. Point h sits at sample h * hopSamples;
    gain between points is interpolated linearly (in linear gain), which keeps
    every change smooth and click-free. */
struct GainCurve
{
    int hopSamples = 240;
    std::vector<float> gainDb;

    float atSample (std::int64_t sample) const noexcept;
    std::size_t size() const noexcept { return gainDb.size(); }
};

/** A user edit of the gain curve over [start, start + values.size() * hop).
    `locked` overrides came from Lock (frozen automatic values); the others
    were drawn by hand. Both are kept when the automatic curve is recomputed. */
struct CurveOverride
{
    std::int64_t start = 0;        // sample, multiple of hopSamples
    int hopSamples = 240;
    std::vector<float> gainDb;
    bool locked = false;

    std::int64_t end() const noexcept { return start + std::int64_t (gainDb.size()) * hopSamples; }
    bool operator== (const CurveOverride&) const = default;
};
} // namespace vc
