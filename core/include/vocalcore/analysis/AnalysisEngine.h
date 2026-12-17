#pragma once

#include "Analyzer.h"
#include "vocalcore/AudioBuffer.h"

#include <atomic>
#include <list>
#include <memory>
#include <mutex>

namespace vc
{
/** Thread-safe LRU cache of analysis results, keyed by
    (content hash, settings hash). Results are immutable and shared. */
class AnalysisCache
{
public:
    explicit AnalysisCache (std::size_t maxEntries = 16) : capacity (maxEntries) {}

    struct Key
    {
        std::uint64_t content = 0, settings = 0;
        bool operator== (const Key&) const = default;
    };

    std::shared_ptr<const AnalysisResult> find (const Key& key);
    void insert (const Key& key, std::shared_ptr<const AnalysisResult> result);

    /** Drops every entry for this content (e.g. the host changed the take). */
    void invalidateContent (std::uint64_t contentHash);
    void clear();
    std::size_t size() const;

private:
    mutable std::mutex mutex;
    std::size_t capacity;
    std::list<std::pair<Key, std::shared_ptr<const AnalysisResult>>> entries;   // front = most recent
};

/** The single shared analysis pass. One instance per document; call from
    background threads only. */
class AnalysisEngine
{
public:
    explicit AnalysisEngine (std::size_t cacheCapacity = 16) : cache (cacheCapacity) {}

    /** Mixes to mono, then returns a cached result or analyses.
        Returns nullptr if cancelled. */
    std::shared_ptr<const AnalysisResult> analyze (const AudioBuffer& audio,
                                                   const AnalysisSettings& settings = {},
                                                   const analysis::Hooks& hooks = {});

    AnalysisCache& getCache() noexcept { return cache; }

    /** Counts real analysis runs (cache misses); for tests and diagnostics. */
    std::size_t runs() const noexcept { return numRuns.load(); }

private:
    AnalysisCache cache;
    std::atomic<std::size_t> numRuns { 0 };
};
} // namespace vc
