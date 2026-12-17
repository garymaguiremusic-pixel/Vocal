#pragma once

#include "AnalysisTypes.h"

#include <functional>
#include <span>

namespace vc::analysis
{
/** Progress (0..1) and cancellation hooks. shouldCancel may be empty. */
struct Hooks
{
    std::function<void (float)> progress;
    std::function<bool()> shouldCancel;

    bool cancelled() const { return shouldCancel && shouldCancel(); }
    void report (float p) const { if (progress) progress (p); }
};

// Individual stages, exposed so each can be unit-tested on its own.
FrameTrack computeFrames (std::span<const float> mono, double sampleRate, const Hooks& hooks = {});
void computeLoudness (std::span<const float> mono, double sampleRate, AnalysisResult& r);
void computeActivity (AnalysisResult& r);
void computeSegments (AnalysisResult& r);
void detectSibilance (AnalysisResult& r);
void detectBreaths (AnalysisResult& r);
void detectPlosives (std::span<const float> mono, AnalysisResult& r);
void detectClicks (std::span<const float> mono, AnalysisResult& r, const Hooks& hooks = {});
void measureRegionLoudness (AnalysisResult& r);

/** K-weighted loudness (LUFS) of [start, end), ignoring hops covered by
    events of the given types (default: all event types). */
float spanLoudness (const AnalysisResult& r, std::int64_t start, std::int64_t end, bool excludeEvents = true);

/** Runs every stage. Returns an empty result with numSamples == 0 if cancelled. */
AnalysisResult analyze (std::span<const float> mono, double sampleRate,
                        const AnalysisSettings& settings = {}, const Hooks& hooks = {});

std::uint64_t hashContent (std::span<const float> mono, double sampleRate);
} // namespace vc::analysis
