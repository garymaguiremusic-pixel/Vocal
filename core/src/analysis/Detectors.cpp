#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/dsp/Biquad.h"
#include "vocalcore/dsp/LPC.h"
#include "RegionUtils.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace vc::analysis
{
namespace
{
    float maxOver (const std::vector<float>& v, std::size_t a, std::size_t b)
    {
        float m = -200.0f;
        for (auto i = a; i < std::min (b, v.size()); ++i) m = std::max (m, v[i]);
        return m;
    }

    float meanOver (const std::vector<float>& v, std::size_t a, std::size_t b)
    {
        b = std::min (b, v.size());
        if (b <= a) return 0.0f;
        return std::accumulate (v.begin() + std::ptrdiff_t (a), v.begin() + std::ptrdiff_t (b), 0.0f) / float (b - a);
    }

    std::vector<char> eventMask (const AnalysisResult& r, std::initializer_list<EventType> types)
    {
        std::vector<char> m (r.frames.size(), 0);
        for (const auto& e : r.events)
            if (std::find (types.begin(), types.end(), e.type) != types.end())
                markSpan (m, e.start, e.end, r.frames.hopSamples);
        return m;
    }

    float toDb (double ms) { return ms > 1e-14 ? float (10.0 * std::log10 (ms)) : -140.0f; }
}

//==============================================================================
// Sibilance: strong energy above 4.5 kHz, unvoiced, clearly above the floor.
void detectSibilance (AnalysisResult& r)
{
    const auto& f = r.frames;
    const auto n = f.size();
    const auto hop = f.hopSamples;
    std::vector<char> mask (n, 0);

    for (std::size_t h = 0; h < n; ++h)
        mask[h] = f.hfRatio[h] >= r.settings.sibilanceHfRatio
               && f.periodicity[h] < r.settings.voicedPeriodicity + 0.15f
               && f.rmsDb[h] > r.noiseFloorDb + r.settings.vadOffDb;

    for (const auto& reg : maskToRegions (mask, hop, hopsFor (0.025, r.sampleRate, hop), 2, r.numSamples))
    {
        const auto a = std::size_t (reg.start / hop), b = std::size_t ((reg.end + hop - 1) / hop);
        if (double (reg.end - reg.start) / r.sampleRate > 0.6) continue;   // sustained noise, not a sibilant

        Event e;
        e.type = EventType::Sibilance;
        e.start = std::max<std::int64_t> (0, reg.start - hop / 2);
        e.end = std::min (r.numSamples, reg.end + hop / 2);
        e.strength = meanOver (f.hfRatio, a, b) / r.settings.sibilanceHfRatio;
        e.levelDb = maxOver (f.rmsDb, a, b);
        r.events.push_back (e);
    }
}

//==============================================================================
// Plosives: a sudden low-frequency burst (< 100 Hz) that dominates the spectrum.
void detectPlosives (std::span<const float> x, AnalysisResult& r)
{
    const double sr = r.sampleRate;
    const auto block = std::max<std::size_t> (1, std::size_t (sr * 0.001));   // 1 ms
    const auto numBlocks = x.size() / block;
    if (numBlocks < 100) return;

    dsp::Biquad lp1 (dsp::BiquadCoeffs::lowPass (sr, 100.0)), lp2 (dsp::BiquadCoeffs::lowPass (sr, 100.0));
    std::vector<float> lfDb (numBlocks), fullDb (numBlocks);
    std::vector<double> lfE (numBlocks), fullE (numBlocks);
    for (std::size_t b = 0; b < numBlocks; ++b)
    {
        double sl = 0, sf = 0;
        for (std::size_t i = b * block; i < (b + 1) * block; ++i)
        {
            const double y = lp2.process (lp1.process (x[i]));
            sl += y * y;
            sf += double (x[i]) * x[i];
        }
        lfE[b] = sl / double (block);
        fullE[b] = sf / double (block);
        lfDb[b] = toDb (lfE[b]);
        fullDb[b] = toDb (fullE[b]);
    }

    const auto overlapsSibilance = eventMask (r, { EventType::Sibilance });
    std::vector<float> window;

    for (std::size_t b = 60; b + 30 < numBlocks; ++b)
    {
        // Level just before: median of the LF level 10-60 ms earlier.
        window.assign (lfDb.begin() + std::ptrdiff_t (b - 60), lfDb.begin() + std::ptrdiff_t (b - 10));
        std::nth_element (window.begin(), window.begin() + std::ptrdiff_t (window.size() / 2), window.end());
        const float before = window[window.size() / 2];

        if (lfDb[b] - before < r.settings.plosiveRiseDb || lfDb[b] < r.noiseFloorDb + 15.0f)
            continue;

        // Peak within the next 30 ms, LF share over the first 20 ms of the burst.
        std::size_t peak = b;
        for (auto k = b; k < b + 30; ++k) if (lfDb[k] > lfDb[peak]) peak = k;
        double sl = 0, sf = 1e-20;
        for (auto k = b; k < b + 20; ++k) { sl += lfE[k]; sf += fullE[k]; }
        const float share = float (sl / sf);

        if (share < r.settings.plosiveLfRatio || overlapsSibilance[std::min (overlapsSibilance.size() - 1, b * block / std::size_t (r.frames.hopSamples))])
            continue;

        auto end = peak;
        while (end < numBlocks && end < b + 150 && lfDb[end] > lfDb[peak] - 18.0f) ++end;

        Event e;
        e.type = EventType::Plosive;
        e.start = std::int64_t ((b >= 3 ? b - 3 : 0) * block);
        e.end = std::min (r.numSamples, std::int64_t (end * block));
        e.strength = (share / r.settings.plosiveLfRatio) * std::min (1.5f, (lfDb[b] - before) / r.settings.plosiveRiseDb);
        e.levelDb = lfDb[peak];
        r.events.push_back (e);
        b = end + 20;   // no re-trigger inside the same burst
    }
}

//==============================================================================
// Breaths: unvoiced, noise-like, well below the singer's typical level, and not
// a consonant sandwiched between voiced sounds.
void detectBreaths (AnalysisResult& r)
{
    const auto& f = r.frames;
    const auto n = f.size();
    const auto hop = f.hopSamples;
    const double sr = r.sampleRate;
    const auto taken = eventMask (r, { EventType::Sibilance, EventType::Plosive });

    std::vector<char> mask (n, 0);
    for (std::size_t h = 0; h < n; ++h)
        mask[h] = ! taken[h]
               && f.rmsDb[h] > r.noiseFloorDb + 4.0f
               && f.rmsDb[h] < r.typicalVoicedDb - r.settings.breathBelowVoiceDb * 0.5f
               && f.periodicity[h] < r.settings.voicedPeriodicity
               && f.hfRatio[h] < r.settings.sibilanceHfRatio;

    const auto look = hopsFor (0.06, sr, hop);
    for (const auto& reg : maskToRegions (mask, hop, hopsFor (0.12, sr, hop), 3, r.numSamples))
    {
        const auto a = std::size_t (reg.start / hop), b = std::size_t ((reg.end + hop - 1) / hop);
        const double seconds = double (reg.end - reg.start) / sr;
        if (seconds > 1.5) continue;

        // The breath as a whole must sit well below the voice (judged on its
        // median level, so a louder middle does not split one breath into two).
        std::vector<float> levels (f.rmsDb.begin() + std::ptrdiff_t (a), f.rmsDb.begin() + std::ptrdiff_t (std::min (b, n)));
        std::nth_element (levels.begin(), levels.begin() + std::ptrdiff_t (levels.size() / 2), levels.end());
        if (levels[levels.size() / 2] > r.typicalVoicedDb - r.settings.breathBelowVoiceDb)
            continue;

        auto voicedNear = [&] (std::size_t from, std::size_t to)
        {
            for (auto h = from; h < std::min (to, n); ++h) if (r.isVoicedHop (h)) return true;
            return false;
        };
        const bool voicedBefore = voicedNear (a >= look ? a - look : 0, a);
        const bool voicedAfter = voicedNear (b, b + look);
        if (voicedBefore && voicedAfter && seconds < 0.25)
            continue;   // an unvoiced consonant inside a word

        Event e;
        e.type = EventType::Breath;
        e.start = reg.start;
        e.end = reg.end;
        e.levelDb = maxOver (f.rmsDb, a, b);
        e.strength = std::clamp ((r.typicalVoicedDb - e.levelDb) / r.settings.breathBelowVoiceDb, 0.0f, 3.0f);
        e.context = EventContext::BetweenPhrases;
        r.events.push_back (e);
    }
}

//==============================================================================
// Clicks: isolated spikes in the LPC residual. Glottal pulses are periodic, so
// each candidate is compared with the largest residual peak in its +/-12 ms
// neighbourhood (excluding itself): only isolated spikes stand out.
void detectClicks (std::span<const float> x, AnalysisResult& r, const Hooks& hooks)
{
    const double sr = r.sampleRate;
    const auto n = x.size();
    const int order = std::clamp (int (sr / 2000.0) + 4, 12, 40);
    const auto blockLen = std::size_t (sr * 0.010), winLen = std::size_t (sr * 0.030);
    if (n < winLen * 2) return;

    std::vector<float> residual (n, 0.0f), win (winLen);
    for (std::size_t start = 0; start < n; start += blockLen)
    {
        if (((start / blockLen) & 63) == 0 && hooks.cancelled()) return;

        const auto c = start + blockLen / 2;
        const auto w0 = c > winLen / 2 ? std::min (c - winLen / 2, n - winLen) : 0;
        for (std::size_t i = 0; i < winLen; ++i)
            win[i] = x[w0 + i] * float (0.5 - 0.5 * std::cos (2 * 3.14159265358979 * double (i) / double (winLen)));
        const auto a = dsp::lpcCoefficients (win.data(), winLen, order);

        for (auto i = start; i < std::min (n, start + blockLen); ++i)
        {
            double e = x[i];
            for (std::size_t k = 1; k < a.size() && k <= i; ++k) e += a[k] * x[i - k];
            residual[i] = float (e);
        }
    }

    // Per-1 ms block maxima of |residual|.
    const auto blk = std::max<std::size_t> (1, std::size_t (sr * 0.001));
    const auto nb = n / blk;
    std::vector<float> bmax (nb, 0.0f);
    std::vector<std::size_t> bpos (nb, 0);
    for (std::size_t b = 0; b < nb; ++b)
        for (auto i = b * blk; i < (b + 1) * blk; ++i)
            if (std::abs (residual[i]) > bmax[b]) { bmax[b] = std::abs (residual[i]); bpos[b] = i; }

    const auto excluded = eventMask (r, { EventType::Plosive });
    const float floorAmp = std::pow (10.0f, r.noiseFloorDb / 20.0f);
    const std::size_t reach = 12;

    std::vector<char> inWord (r.frames.size(), 0);
    for (const auto& w : r.words) markSpan (inWord, w.start, w.end, r.frames.hopSamples);

    for (std::size_t b = reach; b + reach < nb; ++b)
    {
        // Local peak among its immediate neighbours only (one event per spike).
        if (bmax[b] < bmax[b - 1] || bmax[b] < bmax[b + 1]) continue;

        float neighbourhood = 0.0f;
        for (auto k = b - reach; k <= b + reach; ++k)
            if (k + 1 < b || k > b + 1) neighbourhood = std::max (neighbourhood, bmax[k]);
        neighbourhood = std::max (neighbourhood, floorAmp);

        const float strength = bmax[b] / neighbourhood;
        if (strength < r.settings.clickCandidateStrength) continue;

        const auto hopIdx = std::min (r.frames.size() - 1, bpos[b] / std::size_t (r.frames.hopSamples));
        if (excluded[hopIdx]) continue;

        // Extent: where |residual| falls below a quarter of the neighbourhood level.
        auto s = bpos[b], e = bpos[b];
        const float edge = neighbourhood * 0.25f + 1e-9f;
        while (s > 0 && bpos[b] - s < 3 * blk && std::abs (residual[s - 1]) > edge) --s;
        while (e + 1 < n && e - bpos[b] < 3 * blk && std::abs (residual[e + 1]) > edge) ++e;

        const auto pad = std::int64_t (sr * 0.0005);
        Event ev;
        ev.type = EventType::Click;
        ev.start = std::max<std::int64_t> (0, std::int64_t (s) - pad);
        ev.end = std::min (r.numSamples, std::int64_t (e) + 1 + pad);
        ev.strength = strength;
        ev.levelDb = 20.0f * std::log10 (std::max (1e-9f, std::abs (x[bpos[b]])));
        ev.context = inWord[hopIdx] ? EventContext::InWord : EventContext::BetweenPhrases;
        r.events.push_back (ev);
        b += 2;
    }
}

//==============================================================================
std::uint64_t hashContent (std::span<const float> mono, double sampleRate)
{
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h] (const void* p, std::size_t len)
    {
        const auto* bytes = static_cast<const unsigned char*> (p);
        for (std::size_t i = 0; i < len; ++i) { h ^= bytes[i]; h *= 1099511628211ull; }
    };
    mix (&sampleRate, sizeof sampleRate);
    const auto len = std::uint64_t (mono.size());
    mix (&len, sizeof len);
    mix (mono.data(), mono.size_bytes());
    return h;
}

AnalysisResult analyze (std::span<const float> mono, double sampleRate, const AnalysisSettings& settings, const Hooks& hooks)
{
    AnalysisResult r;
    r.sampleRate = sampleRate;
    r.numSamples = std::int64_t (mono.size());
    r.settings = settings;

    auto stage = [&] (float from, float to)
    {
        return Hooks { [&hooks, from, to] (float p) { hooks.report (from + (to - from) * p); }, hooks.shouldCancel, hooks.maxThreads };
    };

    r.frames = computeFrames (mono, sampleRate, stage (0.0f, 0.6f));
    if (hooks.cancelled()) return {};
    computeLoudness (mono, sampleRate, r);
    computeActivity (r);
    hooks.report (0.65f);

    detectSibilance (r);
    detectPlosives (mono, r);
    detectBreaths (r);
    computeSegments (r);
    hooks.report (0.7f);
    if (hooks.cancelled()) return {};

    detectClicks (mono, r, stage (0.7f, 0.98f));
    if (hooks.cancelled()) return {};

    std::sort (r.events.begin(), r.events.end(), [] (const Event& a, const Event& b) { return a.start < b.start; });
    measureRegionLoudness (r);
    r.contentHash = hashContent (mono, sampleRate);
    hooks.report (1.0f);
    return r;
}
} // namespace vc::analysis
