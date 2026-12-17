#include "vocalcore/analysis/AnalysisTypes.h"

#include <cstring>

namespace vc
{
std::uint64_t AnalysisSettings::hash() const noexcept
{
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h] (const void* p, std::size_t len)
    {
        const auto* b = static_cast<const unsigned char*> (p);
        for (std::size_t i = 0; i < len; ++i) { h ^= b[i]; h *= 1099511628211ull; }
    };
    mix (&algorithmVersion, sizeof algorithmVersion);
    for (float v : { vadOnDb, vadOffDb, voicedPeriodicity, phraseGapSeconds, sibilanceHfRatio,
                     breathBelowVoiceDb, plosiveLfRatio, plosiveRiseDb, clickCandidateStrength })
        mix (&v, sizeof v);
    return h;
}
} // namespace vc
