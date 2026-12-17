#include "vocalcore/analysis/AnalysisEngine.h"

namespace vc
{
std::shared_ptr<const AnalysisResult> AnalysisCache::find (const Key& key)
{
    std::lock_guard<std::mutex> lock (mutex);
    for (auto it = entries.begin(); it != entries.end(); ++it)
        if (it->first == key)
        {
            entries.splice (entries.begin(), entries, it);   // mark most recent
            return entries.front().second;
        }
    return nullptr;
}

void AnalysisCache::insert (const Key& key, std::shared_ptr<const AnalysisResult> result)
{
    std::lock_guard<std::mutex> lock (mutex);
    entries.remove_if ([&key] (const auto& e) { return e.first == key; });
    entries.emplace_front (key, std::move (result));
    while (entries.size() > capacity)
        entries.pop_back();
}

void AnalysisCache::invalidateContent (std::uint64_t contentHash)
{
    std::lock_guard<std::mutex> lock (mutex);
    entries.remove_if ([contentHash] (const auto& e) { return e.first.content == contentHash; });
}

void AnalysisCache::clear()
{
    std::lock_guard<std::mutex> lock (mutex);
    entries.clear();
}

std::size_t AnalysisCache::size() const
{
    std::lock_guard<std::mutex> lock (mutex);
    return entries.size();
}

std::shared_ptr<const AnalysisResult> AnalysisEngine::analyze (const AudioBuffer& audio,
                                                               const AnalysisSettings& settings,
                                                               const analysis::Hooks& hooks)
{
    const auto mono = audio.mixToMono();
    const AnalysisCache::Key key { analysis::hashContent (mono, audio.sampleRate), settings.hash() };

    if (auto hit = cache.find (key))
    {
        hooks.report (1.0f);
        return hit;
    }

    auto result = std::make_shared<AnalysisResult> (analysis::analyze (mono, audio.sampleRate, settings, hooks));
    if (hooks.cancelled() || (result->numSamples == 0 && ! mono.empty()))
        return nullptr;

    ++numRuns;
    cache.insert (key, result);
    return result;
}
} // namespace vc
