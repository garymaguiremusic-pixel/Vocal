#include "vocalcore/cleanup/Cleanup.h"
#include "vocalcore/dsp/Biquad.h"
#include "vocalcore/dsp/LPC.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vc::cleanup
{
namespace
{
    constexpr float kPi = std::numbers::pi_v<float>;

    std::int64_t samplesFor (double sr, double seconds) { return std::max<std::int64_t> (1, std::int64_t (sr * seconds)); }

    float dbToGain (float db) { return std::pow (10.0f, db / 20.0f); }

    void zeroPhase (std::span<const float> x, std::span<float> out, const dsp::BiquadCoeffs& c)
    {
        dsp::Biquad f (c);
        for (std::size_t i = 0; i < x.size(); ++i) out[i] = f.process (x[i]);
        f.reset();
        for (std::size_t i = x.size(); i-- > 0;) out[i] = f.process (out[i]);
    }

    /** Linear prediction of `count` samples following `context` (in time
        order) into out, using the scratch memory. */
    void predictForward (std::span<const float> context, std::size_t count, int order, GapScratch& m, float* out) noexcept
    {
        const auto n = context.size();
        for (std::size_t i = 0; i < n; ++i)
            m.win[i] = context[i] * (0.5f - 0.5f * std::cos (2.0f * kPi * float (i) / float (n)));
        dsp::lpcCoefficientsInto (m.win.data(), n, order, m.a.data(), m.r.data(), m.tmp.data());

        float* hist = m.ext.data();
        std::copy (context.begin(), context.end(), hist);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto len = n + i;
            double p = 0.0;
            for (std::size_t k = 1; k <= std::size_t (order) && k <= len; ++k)
                p -= m.a[k] * hist[len - k];
            out[i] = float (p);
            hist[len] = out[i];
        }
    }

    //==========================================================================
    void processPlosive (AudioBuffer& audio, const PlannedEvent& p)
    {
        const double sr = audio.sampleRate;
        const auto n = std::int64_t (audio.numSamples());
        const auto pre = samplesFor (sr, 0.005), post = samplesFor (sr, 0.020), margin = samplesFor (sr, 0.1);
        const auto a = p.event.start, b = p.event.end;
        const auto w0 = std::max<std::int64_t> (0, a - pre - margin), w1 = std::min (n, b + post + margin);
        if (w1 <= w0) return;

        const double cutoff = std::clamp (60.0 + 120.0 * double (p.amount), 60.0, 300.0);
        const float mix = std::min (1.0f, p.amount * 2.0f);
        std::vector<float> hp (std::size_t (w1 - w0));

        for (auto& ch : audio.channels)
        {
            std::span<const float> local (ch.data() + w0, hp.size());
            zeroPhaseHighPass (local, hp, sr, cutoff);
            for (auto i = std::max (w0, a - pre); i < std::min (w1, b + post); ++i)
            {
                const float w = mix * fadeWeight (i, a, b, pre, post);
                ch[std::size_t (i)] += w * (hp[std::size_t (i - w0)] - ch[std::size_t (i)]);
            }
        }
    }

    void processClick (AudioBuffer& audio, const PlannedEvent& p)
    {
        for (auto& ch : audio.channels)
            interpolateGap (ch, p.event.start, p.event.end, audio.sampleRate);
    }

    void processBreath (AudioBuffer& audio, std::span<const float> mono, const PlannedEvent& p)
    {
        const double sr = audio.sampleRate;
        const auto snap = samplesFor (sr, 0.002);
        const auto a = nearestZeroCrossing (mono, p.event.start, snap);
        const auto b = nearestZeroCrossing (mono, p.event.end, snap);
        if (b <= a) return;

        // Fades sit inside the breath so the neighbouring words keep their onsets.
        const auto fade = std::min (samplesFor (sr, 0.015), std::max<std::int64_t> (1, (b - a) / 4));
        const float g = dbToGain (p.amount);
        for (auto& ch : audio.channels)
            for (auto i = a; i < b; ++i)
            {
                const float w = fadeWeight (i, a + fade, b - fade, fade, fade);
                ch[std::size_t (i)] *= 1.0f + w * (g - 1.0f);
            }
    }

    void processSibilance (AudioBuffer& audio, const PlannedEvent& p)
    {
        const double sr = audio.sampleRate;
        const auto n = std::int64_t (audio.numSamples());
        const auto fade = samplesFor (sr, 0.004), margin = samplesFor (sr, 0.02);
        const auto a = p.event.start, b = p.event.end;
        const auto w0 = std::max<std::int64_t> (0, a - fade - margin), w1 = std::min (n, b + fade + margin);
        if (w1 <= w0) return;

        const float g = dbToGain (p.amount);
        std::vector<float> low (std::size_t (w1 - w0)), tmp (low.size());
        for (auto& ch : audio.channels)
        {
            // Zero-phase 4th-order low band; high band = x - low, so the bands
            // sum back to x exactly.
            zeroPhaseLowPass (std::span<const float> (ch.data() + w0, low.size()), tmp, sr, kDeEssCrossoverHz);
            zeroPhaseLowPass (tmp, low, sr, kDeEssCrossoverHz);
            for (auto i = std::max (w0, a - fade); i < std::min (w1, b + fade); ++i)
            {
                const float w = fadeWeight (i, a, b, fade, fade);
                const auto j = std::size_t (i - w0);
                const float high = ch[std::size_t (i)] - low[j];
                ch[std::size_t (i)] = low[j] + (1.0f + w * (g - 1.0f)) * high;
            }
        }
    }
} // namespace

//==============================================================================
float clickThreshold (float sensitivityPercent, const AnalysisSettings& settings) noexcept
{
    if (sensitivityPercent <= 0.0f) return std::numeric_limits<float>::infinity();
    const float s = std::min (sensitivityPercent, 100.0f) / 100.0f;
    return settings.clickCandidateStrength * std::pow (8.0f, 1.0f - s);
}

int findOverride (const Event& e, const std::vector<EventOverride>& overrides) noexcept
{
    int best = -1;
    std::int64_t bestOverlap = 0;
    for (std::size_t i = 0; i < overrides.size(); ++i)
    {
        const auto& o = overrides[i];
        if (o.type != e.type) continue;
        const auto overlap = std::min (o.end, e.end) - std::max (o.start, e.start);
        if (overlap > bestOverlap) { bestOverlap = overlap; best = int (i); }
    }
    return best;
}

std::vector<PlannedEvent> plan (const AnalysisResult& analysis, const EditDocument& edits)
{
    const auto& c = edits.cleanup;
    std::vector<PlannedEvent> out;
    out.reserve (analysis.events.size());

    for (std::size_t i = 0; i < analysis.events.size(); ++i)
    {
        PlannedEvent p;
        p.eventIndex = i;
        p.event = analysis.events[i];
        p.overrideIndex = findOverride (p.event, edits.eventOverrides);
        float scale = 1.0f;
        if (p.overrideIndex >= 0)
        {
            const auto& o = edits.eventOverrides[std::size_t (p.overrideIndex)];
            p.action = o.action;
            scale = std::clamp (o.amountPercent, 0.0f, 200.0f) / 100.0f;
        }
        const bool bypass = p.action == EventAction::Bypass;

        switch (p.event.type)
        {
            case EventType::Plosive:
                p.amount = c.plosivePercent / 100.0f * scale;
                p.active = ! bypass && p.amount > 0.0f;
                break;
            case EventType::Click:
            {
                const float sens = p.event.context == EventContext::InWord ? c.clickInWordsPercent : c.clickBetweenPercent;
                p.amount = 1.0f;
                p.active = ! bypass && scale > 0.0f
                           && (p.action == EventAction::Force || p.event.strength >= clickThreshold (sens, analysis.settings));
                break;
            }
            case EventType::Breath:
                p.amount = c.breathGainDb * scale;
                p.active = ! bypass && p.amount < -0.01f;
                break;
            case EventType::Sibilance:
                p.amount = c.sibilanceGainDb * scale;
                p.active = ! bypass && p.amount < -0.01f;
                break;
        }
        out.push_back (p);
    }
    return out;
}

bool apply (AudioBuffer& audio, const AnalysisResult& analysis, const EditDocument& edits,
            const std::function<bool()>& cancel)
{
    if (audio.numSamples() == 0 || std::int64_t (audio.numSamples()) != analysis.numSamples) return true;

    const auto planned = plan (analysis, edits);
    auto cancelled = [&] { return cancel && cancel(); };

    // Order: low-frequency pops first, then clicks (so the repair predicts from
    // de-popped audio), then the gain-type modules.
    for (const auto type : { EventType::Plosive, EventType::Click, EventType::Breath, EventType::Sibilance })
    {
        std::vector<float> mono;
        if (type == EventType::Breath) mono = audio.mixToMono();

        for (const auto& p : planned)
        {
            if (! p.active || p.event.type != type) continue;
            if (cancelled()) return false;
            switch (type)
            {
                case EventType::Plosive:   processPlosive (audio, p); break;
                case EventType::Click:     processClick (audio, p); break;
                case EventType::Breath:    processBreath (audio, mono, p); break;
                case EventType::Sibilance: processSibilance (audio, p); break;
            }
        }
    }
    return true;
}

//==============================================================================
std::int64_t nearestZeroCrossing (std::span<const float> x, std::int64_t pos, std::int64_t radius) noexcept
{
    const auto n = std::int64_t (x.size());
    auto crossesAt = [&] (std::int64_t i) { return i > 0 && i < n && ((x[std::size_t (i - 1)] < 0.0f) != (x[std::size_t (i)] < 0.0f)); };
    for (std::int64_t d = 0; d <= radius; ++d)
    {
        if (crossesAt (pos - d)) return pos - d;
        if (crossesAt (pos + d)) return pos + d;
    }
    return std::clamp<std::int64_t> (pos, 0, n);
}

void GapScratch::prepare (std::size_t context, std::size_t gap, int order)
{
    maxContext = context;
    maxGap = gap;
    maxOrder = order;
    win.assign (context, 0.0f);
    ext.assign (context + gap + 1, 0.0f);
    reversed.assign (context, 0.0f);
    backward.assign (gap, 0.0f);
    a.assign (std::size_t (order) + 1, 0.0);
    r.assign (std::size_t (order) + 1, 0.0);
    tmp.assign (std::size_t (order) + 1, 0.0);
}

void interpolateGap (std::span<float> x, std::int64_t start, std::int64_t end, double sampleRate)
{
    const auto len = std::max<std::int64_t> (0, end - start);
    const auto ctx = std::max<std::int64_t> (4 * len, std::int64_t (0.01 * sampleRate));
    GapScratch scratch;
    scratch.prepare (std::size_t (ctx), std::size_t (len), 32);
    interpolateGap (x, start, end, sampleRate, scratch);
}

bool interpolateGap (std::span<float> x, std::int64_t start, std::int64_t end, double sampleRate, GapScratch& m) noexcept
{
    const auto n = std::int64_t (x.size());
    start = std::clamp<std::int64_t> (start, 0, n);
    end = std::clamp<std::int64_t> (end, start, n);
    const auto len = end - start;
    if (len <= 0) return true;
    if (std::size_t (len) > m.maxGap) return false;

    const auto ctx = std::min (std::max<std::int64_t> (4 * len, std::int64_t (0.01 * sampleRate)), std::int64_t (m.maxContext));
    const auto leftLen = std::min (ctx, start), rightLen = std::min (ctx, n - end);
    const int order = int (std::clamp<std::int64_t> (std::min (ctx, std::max (leftLen, rightLen)) / 4, 2, std::max (2, m.maxOrder)));
    const bool useLeft = leftLen >= 2 * order, useRight = rightLen >= 2 * order;

    const float leftEdge = start > 0 ? x[std::size_t (start - 1)] : 0.0f;
    const float rightEdge = end < n ? x[std::size_t (end)] : 0.0f;

    // Forward prediction goes straight into the gap (nothing reads the gap).
    if (useLeft)
        predictForward (x.subspan (std::size_t (start - leftLen), std::size_t (leftLen)), std::size_t (len), order, m,
                        x.data() + start);
    // Backward prediction: forward prediction of the time-reversed right context.
    if (useRight)
    {
        for (std::int64_t i = 0; i < rightLen; ++i) m.reversed[std::size_t (i)] = x[std::size_t (end + rightLen - 1 - i)];
        predictForward ({ m.reversed.data(), std::size_t (rightLen) }, std::size_t (len), order, m, m.backward.data());
    }

    for (std::int64_t i = 0; i < len; ++i)
    {
        const float t = float (i + 1) / float (len + 1);
        const float w = std::sin (0.5f * kPi * t) * std::sin (0.5f * kPi * t);   // 0 -> 1 across the gap
        const float f = useLeft ? x[std::size_t (start + i)] : 0.0f;
        const float b = useRight ? m.backward[std::size_t (len - 1 - i)] : 0.0f;
        float v;
        if (useLeft && useRight) v = (1.0f - w) * f + w * b;
        else if (useLeft)        v = f * (1.0f - w);
        else if (useRight)       v = b * w;
        else                     v = leftEdge + (rightEdge - leftEdge) * t;
        x[std::size_t (start + i)] = v;
    }
    return true;
}

void zeroPhaseHighPass (std::span<const float> x, std::span<float> out, double sampleRate, double cutoffHz)
{
    zeroPhase (x, out, dsp::BiquadCoeffs::highPass (sampleRate, cutoffHz));
}

void zeroPhaseLowPass (std::span<const float> x, std::span<float> out, double sampleRate, double cutoffHz)
{
    zeroPhase (x, out, dsp::BiquadCoeffs::lowPass (sampleRate, std::min (cutoffHz, sampleRate * 0.45)));
}

float fadeWeight (std::int64_t i, std::int64_t a, std::int64_t b, std::int64_t fadeIn, std::int64_t fadeOut) noexcept
{
    if (i >= a && i < b) return 1.0f;
    if (i < a)
    {
        if (fadeIn <= 0 || i < a - fadeIn) return 0.0f;
        return 0.5f - 0.5f * std::cos (kPi * float (i - (a - fadeIn)) / float (fadeIn));
    }
    if (fadeOut <= 0 || i >= b + fadeOut) return 0.0f;
    return 0.5f + 0.5f * std::cos (kPi * float (i - b) / float (fadeOut));
}
} // namespace vc::cleanup
