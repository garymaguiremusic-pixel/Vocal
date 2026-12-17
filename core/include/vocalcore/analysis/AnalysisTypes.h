#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace vc
{
enum class EventType : std::uint8_t { Breath = 0, Sibilance = 1, Plosive = 2, Click = 3 };

inline constexpr std::string_view toString (EventType t)
{
    switch (t)
    {
        case EventType::Breath:    return "Breath";
        case EventType::Sibilance: return "Sibilance";
        case EventType::Plosive:   return "Plosive";
        case EventType::Click:     return "Click";
    }
    return "?";
}

/** Where an event sits: inside sung/spoken material or in a gap between phrases. */
enum class EventContext : std::uint8_t { InWord = 0, BetweenPhrases = 1 };

/** One detected event, in samples of the original take. */
struct Event
{
    EventType type = EventType::Breath;
    std::int64_t start = 0;            // inclusive
    std::int64_t end = 0;              // exclusive
    float strength = 0.0f;             // detector confidence; >= 1 means "clearly detected"
    float levelDb = -120.0f;           // peak short-time level of the event
    EventContext context = EventContext::InWord;

    std::int64_t length() const noexcept { return end - start; }
};

/** A span of the take (phrase, word, syllable or active region). */
struct Region
{
    std::int64_t start = 0;
    std::int64_t end = 0;
    float loudnessLufs = -200.0f;      // K-weighted loudness of the span, events excluded
};

/** Per-hop features. Hop index i is centred on sample i * hopSamples. */
struct FrameTrack
{
    int hopSamples = 240;
    std::vector<float> rmsDb;          // broadband short-time level
    std::vector<float> kMeanSquare;    // K-weighted mean square over the hop (loudness building block)
    std::vector<float> lfRatio;        // energy share below ~120 Hz
    std::vector<float> hfRatio;        // energy share 4.5-16 kHz (sibilance)
    std::vector<float> flatness;       // spectral flatness 300 Hz-8 kHz (noise-likeness)
    std::vector<float> periodicity;    // normalised autocorrelation peak in 70-500 Hz (voicing)

    std::size_t size() const noexcept { return rmsDb.size(); }
};

/** Analysis tunables. Changing any value invalidates cached results. */
struct AnalysisSettings
{
    std::uint32_t algorithmVersion = 2;   // bump when detector logic changes (2: noise-floor cap)
    float vadOnDb = 9.0f;                 // above noise floor to start activity
    float vadOffDb = 6.0f;                // above noise floor to keep activity
    float voicedPeriodicity = 0.45f;
    float phraseGapSeconds = 0.30f;
    float sibilanceHfRatio = 0.40f;
    float breathBelowVoiceDb = 12.0f;     // breaths sit at least this far below typical voiced level
    float plosiveLfRatio = 0.55f;
    float plosiveRiseDb = 12.0f;
    float clickCandidateStrength = 2.5f;  // lowest click strength recorded as a candidate (peak vs. neighbourhood)

    bool operator== (const AnalysisSettings&) const = default;
    std::uint64_t hash() const noexcept;
};

/** Everything the shared analysis pass produces. Immutable once built and
    shared by the leveler, every clean-up module and the UI. */
struct AnalysisResult
{
    double sampleRate = 48000.0;
    std::int64_t numSamples = 0;
    std::uint64_t contentHash = 0;
    AnalysisSettings settings;

    FrameTrack frames;
    std::vector<float> momentaryLufs;    // 400 ms window centred on each hop (no lag)
    std::vector<float> shortTermLufs;    // 3 s window centred on each hop
    float integratedLufs = -200.0f;      // BS.1770 gated
    float noiseFloorDb = -120.0f;
    float typicalVoicedDb = -120.0f;     // median level of voiced frames

    std::vector<Region> activity;        // voice-activity regions (includes breaths)
    std::vector<Region> phrases;
    std::vector<Region> words;
    std::vector<Region> syllables;
    std::vector<Event> events;           // sorted by start

    std::size_t hopOf (std::int64_t sample) const noexcept
    {
        if (frames.size() == 0 || sample <= 0) return 0;
        const auto h = static_cast<std::size_t> (sample / frames.hopSamples);
        return h < frames.size() ? h : frames.size() - 1;
    }

    bool isVoicedHop (std::size_t h) const noexcept
    {
        return h < frames.size() && frames.periodicity[h] >= settings.voicedPeriodicity
               && frames.rmsDb[h] > noiseFloorDb + settings.vadOnDb;
    }

    std::vector<const Event*> eventsOfType (EventType t) const
    {
        std::vector<const Event*> out;
        for (const auto& e : events) if (e.type == t) out.push_back (&e);
        return out;
    }
};
} // namespace vc
