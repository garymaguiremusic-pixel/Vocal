#include "vocalcore/level/Leveler.h"

#include <algorithm>
#include <cmath>

namespace vc::level
{
Granularity granularityForSpeed (float speed) noexcept
{
    return speed < 34.0f ? Granularity::Phrase : speed < 67.0f ? Granularity::Word : Granularity::Syllable;
}

double smoothingSecondsForSpeed (float speed) noexcept
{
    const double t = std::clamp (double (speed), 0.0, 100.0) / 100.0;
    return 0.250 * std::pow (0.010 / 0.250, t);   // exponential 250 ms -> 10 ms
}

namespace
{
    constexpr float kNoMeasure = -70.0f;   // spans quieter than this are not levelled

    std::size_t hopIndex (std::int64_t sample, int hop, std::size_t n)
    {
        return std::min (n, std::size_t (std::max<std::int64_t> (0, sample) / hop));
    }

    /** Raised-cosine move from `from` to `to` over hops [a, b). */
    void writeTransition (std::vector<float>& v, std::size_t a, std::size_t b, float from, float to)
    {
        for (auto h = a; h < b && h < v.size(); ++h)
        {
            const double t = (double (h - a) + 0.5) / double (b - a);
            v[h] = from + (to - from) * float (0.5 - 0.5 * std::cos (3.14159265358979 * t));
        }
    }

    /** Erosion-style ramp: weight is 0 inside `blocked` hops and rises over
        `ramp` hops outside them, so blocked hops are never partly boosted. */
    std::vector<float> boostWeight (const std::vector<char>& blocked, std::size_t ramp)
    {
        const auto n = blocked.size();
        std::vector<std::size_t> dist (n, n + ramp);
        std::size_t last = n + ramp;
        for (std::size_t h = 0; h < n; ++h) { if (blocked[h]) last = 0; else if (last < n + ramp) ++last; dist[h] = last; }
        last = n + ramp;
        for (std::size_t h = n; h-- > 0;) { if (blocked[h]) last = 0; else if (last < n + ramp) ++last; dist[h] = std::min (dist[h], last); }

        std::vector<float> w (n);
        for (std::size_t h = 0; h < n; ++h)
            w[h] = dist[h] == 0 ? 0.0f : float (0.5 - 0.5 * std::cos (3.14159265358979 * std::min (1.0, double (dist[h]) / double (ramp + 1))));
        return w;
    }
}

GainCurve automaticCurve (const AnalysisResult& r, const LevelerSettings& s)
{
    GainCurve curve;
    curve.hopSamples = r.frames.hopSamples;
    const auto n = r.frames.size();
    const int hop = curve.hopSamples;
    curve.gainDb.assign (n, 0.0f);
    if (n == 0 || ! s.enabled) return curve;

    const auto& segments = [&] () -> const std::vector<Region>&
    {
        switch (granularityForSpeed (s.speedPercent))
        {
            case Granularity::Phrase: return r.phrases;
            case Granularity::Word:   return r.words;
            default:                  return r.syllables;
        }
    }();

    // Reference: the median loudness of the measurable segments.
    std::vector<const Region*> segs;
    std::vector<float> levels;
    for (const auto& seg : segments)
        if (seg.loudnessLufs > kNoMeasure) { segs.push_back (&seg); levels.push_back (seg.loudnessLufs); }
    if (segs.empty()) return curve;
    std::nth_element (levels.begin(), levels.begin() + std::ptrdiff_t (levels.size() / 2), levels.end());
    const float reference = levels[levels.size() / 2];
    const float keep = std::clamp (s.preservePercent / 100.0f, 0.0f, 1.0f);

    // 1. One gain per segment: move toward the target, keep `preserve` of the
    //    segment's deviation from the reference, clamp to the range.
    std::vector<float> gains;
    for (const auto* seg : segs)
    {
        const float wanted = s.targetLufs + keep * (seg->loudnessLufs - reference);
        gains.push_back (std::clamp (wanted - seg->loudnessLufs, -s.rangeDb, s.rangeDb));
    }

    // 2. Hold each gain flat across its segment; move between segments with a
    //    raised-cosine transition that *ends at the next onset* (no lag). When
    //    segments touch or the gap is short, the transition is centred on the
    //    gap and may borrow at most a quarter of each neighbouring segment.
    const auto transition = std::max<std::size_t> (2, std::size_t (std::lround (2.0 * smoothingSecondsForSpeed (s.speedPercent) * r.sampleRate / hop)));
    auto& g = curve.gainDb;
    std::fill (g.begin(), g.begin() + std::ptrdiff_t (hopIndex (segs.front()->end, hop, n)), gains.front());

    for (std::size_t i = 0; i < segs.size(); ++i)
    {
        const auto a = hopIndex (segs[i]->start, hop, n), b = hopIndex (segs[i]->end, hop, n);
        std::fill (g.begin() + std::ptrdiff_t (a), g.begin() + std::ptrdiff_t (b), gains[i]);

        if (i + 1 == segs.size())
        {
            std::fill (g.begin() + std::ptrdiff_t (b), g.end(), gains[i]);
            break;
        }

        const auto nextA = hopIndex (segs[i + 1]->start, hop, n), nextB = hopIndex (segs[i + 1]->end, hop, n);
        const auto gap = nextA > b ? nextA - b : 0;
        std::size_t t0, t1;
        if (gap >= transition)
        {
            t0 = nextA - transition;
            t1 = nextA;
        }
        else
        {
            const auto borrowLeft = (b - a) / 4, borrowRight = (nextB - nextA) / 4;
            const auto extra = (transition - gap + 1) / 2;
            t0 = b - std::min (extra, borrowLeft);
            t1 = std::max (nextA + std::min (extra, borrowRight), t0 + 1);
        }
        std::fill (g.begin() + std::ptrdiff_t (b), g.begin() + std::ptrdiff_t (std::max (b, t0)), gains[i]);
        writeTransition (g, t0, t1, gains[i], gains[i + 1]);
    }

    // 3. Never boost anything that is not voice: everything outside a phrase
    //    (gaps, room noise, stray clicks), and breaths, sibilants, plosives and
    //    noise-floor hops inside one. Cuts still apply there. The boost fades
    //    out over 10 ms on the voice side of each such span.
    std::vector<char> blocked (n, 1);
    for (const auto& p : r.phrases)
        for (auto h = hopIndex (p.start, hop, n); h < hopIndex (p.end, hop, n); ++h)
            blocked[h] = 0;
    for (std::size_t h = 0; h < n; ++h)
        if (r.frames.rmsDb[h] <= r.noiseFloorDb + r.settings.vadOnDb)
            blocked[h] = 1;
    for (const auto& e : r.events)
        if (e.type != EventType::Click)
            for (auto h = hopIndex (e.start, hop, n); h < std::min (n, hopIndex (e.end, hop, n) + 1); ++h)
                blocked[h] = 1;

    const auto w = boostWeight (blocked, std::max<std::size_t> (1, std::size_t (0.010 * r.sampleRate / hop)));
    for (std::size_t h = 0; h < n; ++h)
        if (g[h] > 0.0f) g[h] *= w[h];

    return curve;
}

GainCurve finalCurve (const GainCurve& automatic, const std::vector<CurveOverride>& overrides)
{
    GainCurve out = automatic;
    const auto n = out.gainDb.size();
    constexpr std::size_t fade = 4;   // analysis hops are 5 ms, so 20 ms crossfades

    for (const auto& o : overrides)
    {
        if (o.hopSamples != automatic.hopSamples || o.gainDb.empty()) continue;   // stale grid: ignored
        const auto h0 = std::size_t (std::max<std::int64_t> (0, o.start / o.hopSamples));
        const auto len = o.gainDb.size();
        for (std::size_t i = 0; i < len && h0 + i < n; ++i)
        {
            // Blend weight rises over `fade` hops at each edge of the override.
            const float w = float (std::min ({ std::size_t (fade), i + 1, len - i })) / float (fade);
            const float wc = std::min (1.0f, w);
            out.gainDb[h0 + i] = automatic.gainDb[h0 + i] + (o.gainDb[i] - automatic.gainDb[h0 + i]) * wc;
        }
    }
    return out;
}

//==============================================================================
namespace
{
    /** Removes [start, end) from every override, splitting those that straddle it. */
    std::vector<CurveOverride> cut (const std::vector<CurveOverride>& current, std::int64_t start, std::int64_t end)
    {
        std::vector<CurveOverride> out;
        for (const auto& o : current)
        {
            if (o.end() <= start || o.start >= end) { out.push_back (o); continue; }
            const auto hop = std::int64_t (o.hopSamples);
            if (o.start < start)
            {
                CurveOverride left = o;
                left.gainDb.resize (std::size_t ((start - o.start) / hop));
                if (! left.gainDb.empty()) out.push_back (std::move (left));
            }
            if (o.end() > end)
            {
                const auto skip = std::size_t ((end - o.start + hop - 1) / hop);
                CurveOverride right = o;
                right.start = o.start + std::int64_t (skip) * hop;
                right.gainDb.assign (o.gainDb.begin() + std::ptrdiff_t (skip), o.gainDb.end());
                if (! right.gainDb.empty()) out.push_back (std::move (right));
            }
        }
        return out;
    }

    void insertSorted (std::vector<CurveOverride>& list, CurveOverride o)
    {
        auto it = std::lower_bound (list.begin(), list.end(), o, [] (const auto& a, const auto& b) { return a.start < b.start; });
        list.insert (it, std::move (o));
    }

    std::int64_t floorToHop (std::int64_t s, int hop) { return (std::max<std::int64_t> (0, s) / hop) * hop; }
    std::int64_t ceilToHop (std::int64_t s, int hop)  { return ((std::max<std::int64_t> (0, s) + hop - 1) / hop) * hop; }
}

std::vector<CurveOverride> drawOverride (const std::vector<CurveOverride>& current, int hop,
                                         std::vector<std::pair<std::int64_t, float>> points)
{
    if (points.empty()) return current;
    std::sort (points.begin(), points.end());

    const auto start = floorToHop (points.front().first, hop);
    const auto end = std::max (start + hop, ceilToHop (points.back().first + 1, hop));

    CurveOverride o;
    o.start = start;
    o.hopSamples = hop;
    for (auto s = start; s < end; s += hop)
    {
        // Linear interpolation along the drawn path.
        auto it = std::lower_bound (points.begin(), points.end(), std::make_pair (s, -1e9f));
        float v;
        if (it == points.begin()) v = points.front().second;
        else if (it == points.end()) v = points.back().second;
        else
        {
            const auto& [x1, y1] = *it;
            const auto& [x0, y0] = *std::prev (it);
            v = x1 == x0 ? y1 : y0 + (y1 - y0) * float (s - x0) / float (x1 - x0);
        }
        o.gainDb.push_back (v);
    }

    auto out = cut (current, start, end);
    insertSorted (out, std::move (o));
    return out;
}

std::vector<CurveOverride> lockRange (const std::vector<CurveOverride>& current, const GainCurve& g,
                                      std::int64_t start, std::int64_t end)
{
    start = floorToHop (start, g.hopSamples);
    end = ceilToHop (end, g.hopSamples);
    if (end <= start || g.gainDb.empty()) return current;

    CurveOverride o;
    o.start = start;
    o.hopSamples = g.hopSamples;
    o.locked = true;
    for (auto s = start; s < end; s += g.hopSamples)
        o.gainDb.push_back (g.gainDb[std::min (g.gainDb.size() - 1, std::size_t (s / g.hopSamples))]);

    auto out = cut (current, start, end);
    insertSorted (out, std::move (o));
    return out;
}

std::vector<CurveOverride> resetRange (const std::vector<CurveOverride>& current, int hop, std::int64_t start, std::int64_t end)
{
    return cut (current, floorToHop (start, hop), ceilToHop (end, hop));
}
} // namespace vc::level
