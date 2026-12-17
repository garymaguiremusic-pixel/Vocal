#include "vocalcore/analysis/Analyzer.h"
#include "RegionUtils.h"

#include <algorithm>
#include <cmath>

namespace vc::analysis
{
void computeActivity (AnalysisResult& r)
{
    const auto& f = r.frames;
    const auto n = f.size();
    if (n == 0) return;

    // Noise floor: 10th percentile of frame levels, kept well below the median
    // so takes with almost no silence do not mistake quiet singing for noise.
    // That cap never goes below the 5th percentile, so a steady noise bed that
    // fills much of the take still reads as the floor (not as activity).
    std::vector<float> sorted (f.rmsDb);
    std::sort (sorted.begin(), sorted.end());
    const float p5 = sorted[n / 20], p10 = sorted[n / 10], p50 = sorted[n / 2];
    r.noiseFloorDb = std::min (p10, std::max (p50 - 20.0f, p5));

    std::vector<char> active (n, 0);
    bool on = false;
    for (std::size_t h = 0; h < n; ++h)
    {
        const float above = f.rmsDb[h] - r.noiseFloorDb;
        on = on ? above > r.settings.vadOffDb : above > r.settings.vadOnDb;
        active[h] = on;
    }

    const auto hop = f.hopSamples;
    const double sr = r.sampleRate;
    r.activity = maskToRegions (active, hop, hopsFor (0.03, sr, hop), hopsFor (0.04, sr, hop), r.numSamples);

    std::vector<float> voiced;
    for (std::size_t h = 0; h < n; ++h)
        if (active[h] && f.periodicity[h] >= r.settings.voicedPeriodicity)
            voiced.push_back (f.rmsDb[h]);
    if (! voiced.empty())
    {
        std::nth_element (voiced.begin(), voiced.begin() + std::ptrdiff_t (voiced.size() / 2), voiced.end());
        r.typicalVoicedDb = voiced[voiced.size() / 2];
    }
    else
        r.typicalVoicedDb = p50;
}

namespace
{
    /** Pieces with no voiced hop (a lone "s", a "t" release) carry no
        measurable vocal loudness: fold them into the previous piece (or the
        next one, at the start). */
    std::vector<Region> mergeUnvoiced (std::vector<Region> pieces, const AnalysisResult& r)
    {
        auto hasVoice = [&r] (const Region& p)
        {
            for (auto h = r.hopOf (p.start); h < r.frames.size() && std::int64_t (h) * r.frames.hopSamples < p.end; ++h)
                if (r.isVoicedHop (h)) return true;
            return false;
        };

        std::vector<Region> out;
        bool pendingStart = false;
        std::int64_t carriedStart = 0;
        for (const auto& p : pieces)
        {
            if (hasVoice (p))
            {
                out.push_back (p);
                if (pendingStart) { out.back().start = carriedStart; pendingStart = false; }
            }
            else if (! out.empty())
                out.back().end = p.end;
            else if (! pendingStart)
            {
                carriedStart = p.start;
                pendingStart = true;
            }
        }
        return out;
    }
}

void computeSegments (AnalysisResult& r)
{
    const auto& f = r.frames;
    const auto n = f.size();
    const auto hop = f.hopSamples;
    const double sr = r.sampleRate;
    r.phrases.clear(); r.words.clear(); r.syllables.clear();
    if (n == 0) return;

    // Hops covered by breath events never belong to a phrase.
    std::vector<char> breath (n, 0);
    for (const auto& e : r.events)
        if (e.type == EventType::Breath)
            markSpan (breath, e.start, e.end, hop);

    // Phrases: voiced material joined across short gaps, then widened to take in
    // adjacent unvoiced consonants (but never breaths).
    std::vector<char> voiced (n, 0);
    for (std::size_t h = 0; h < n; ++h) voiced[h] = r.isVoicedHop (h) && ! breath[h];
    auto phrases = maskToRegions (voiced, hop, hopsFor (0.10, sr, hop), hopsFor (r.settings.phraseGapSeconds, sr, hop), r.numSamples);

    const auto maxExtend = hopsFor (0.15, sr, hop);
    for (auto& p : phrases)
    {
        auto h0 = std::size_t (p.start / hop), h1 = std::min (n, std::size_t ((p.end + hop - 1) / hop));
        for (std::size_t k = 0; k < maxExtend && h0 > 0 && ! breath[h0 - 1]
                                && f.rmsDb[h0 - 1] > r.noiseFloorDb + r.settings.vadOffDb; ++k) --h0;
        for (std::size_t k = 0; k < maxExtend && h1 < n && ! breath[h1]
                                && f.rmsDb[h1] > r.noiseFloorDb + r.settings.vadOffDb; ++k) ++h1;
        p.start = std::int64_t (h0) * hop;
        p.end = std::min (r.numSamples, std::int64_t (h1) * hop);
    }
    r.phrases = std::move (phrases);

    // Smoothed level envelope (25 ms) for word and syllable boundaries.
    const auto smoothW = hopsFor (0.025, sr, hop);
    std::vector<float> env (n);
    for (std::size_t h = 0; h < n; ++h)
    {
        double s = 0; std::size_t c = 0;
        for (std::size_t k = (h >= smoothW / 2 ? h - smoothW / 2 : 0); k < std::min (n, h + smoothW / 2 + 1); ++k) { s += f.rmsDb[k]; ++c; }
        env[h] = float (s / double (c));
    }

    for (const auto& p : r.phrases)
    {
        const auto h0 = std::size_t (p.start / hop), h1 = std::min (n, std::size_t ((p.end + hop - 1) / hop));
        auto wordCuts = findDips (env, h0, h1, 10.0f, hopsFor (0.25, sr, hop), hopsFor (0.06, sr, hop));

        // Silent gaps of 25 ms or more inside a phrase are also word boundaries.
        const auto gapMin = hopsFor (0.025, sr, hop);
        std::size_t run = 0;
        for (auto h = h0; h < h1; ++h)
        {
            if (f.rmsDb[h] <= r.noiseFloorDb + r.settings.vadOffDb) ++run;
            else
            {
                if (run >= gapMin) wordCuts.push_back (h - run / 2);
                run = 0;
            }
        }
        std::sort (wordCuts.begin(), wordCuts.end());

        auto words = mergeUnvoiced (cutsToRegions (h0, h1, wordCuts, hop, hopsFor (0.06, sr, hop), r.numSamples), r);
        for (const auto& w : words)
        {
            r.words.push_back (w);
            const auto w0 = std::size_t (w.start / hop), w1 = std::min (n, std::size_t ((w.end + hop - 1) / hop));
            auto sylCuts = findDips (env, w0, w1, 4.0f, hopsFor (0.12, sr, hop), hopsFor (0.07, sr, hop));
            for (const auto& s : mergeUnvoiced (cutsToRegions (w0, w1, sylCuts, hop, hopsFor (0.07, sr, hop), r.numSamples), r))
                r.syllables.push_back (s);
        }
    }
}

void measureRegionLoudness (AnalysisResult& r)
{
    for (auto* list : { &r.activity, &r.phrases, &r.words, &r.syllables })
        for (auto& reg : *list)
            reg.loudnessLufs = spanLoudness (r, reg.start, reg.end);
}
} // namespace vc::analysis
