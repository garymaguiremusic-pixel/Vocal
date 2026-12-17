#include "vocalcore/level/GainCurve.h"

#include <cmath>

namespace vc
{
float GainCurve::atSample (std::int64_t sample) const noexcept
{
    if (gainDb.empty()) return 0.0f;
    if (sample <= 0) return gainDb.front();
    const auto h = std::size_t (sample / hopSamples);
    if (h + 1 >= gainDb.size()) return gainDb.back();
    const float frac = float (sample - std::int64_t (h) * hopSamples) / float (hopSamples);
    return gainDb[h] + (gainDb[h + 1] - gainDb[h]) * frac;
}
} // namespace vc
