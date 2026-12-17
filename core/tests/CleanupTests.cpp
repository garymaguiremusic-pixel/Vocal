#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "TestSignals.h"
#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/cleanup/Cleanup.h"
#include "vocalcore/dsp/LPC.h"

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace vc;
using Catch::Matchers::WithinAbs;

namespace
{
struct Fixture
{
    testsig::ReferenceTake take;
    AudioBuffer original;
    AnalysisResult analysis;

    explicit Fixture (double sr = 48000.0) : take (sr), original (1, take.audio.size(), take.sr)
    {
        original.channels[0] = take.audio;
        analysis = analysis::analyze (take.audio, take.sr);
    }

    AudioBuffer process (const EditDocument& doc) const
    {
        auto out = original;
        REQUIRE (cleanup::apply (out, analysis, doc));
        return out;
    }

    std::int64_t at (double sec) const { return std::int64_t (sec * take.sr); }

    const Event* find (EventType t, double sec) const
    {
        for (const auto& e : analysis.events)
            if (e.type == t && e.start <= at (sec) + at (0.02) && e.end >= at (sec) - at (0.02)) return &e;
        return nullptr;
    }
};

EditDocument allOff()
{
    EditDocument d;
    d.cleanup.breathGainDb = 0;
    d.cleanup.sibilanceGainDb = 0;
    d.cleanup.plosivePercent = 0;
    d.cleanup.clickInWordsPercent = 0;
    d.cleanup.clickBetweenPercent = 0;
    return d;
}

double rmsDb (const std::vector<float>& x, std::int64_t a, std::int64_t b)
{
    double s = 0;
    for (auto i = a; i < b; ++i) s += double (x[std::size_t (i)]) * x[std::size_t (i)];
    return 10.0 * std::log10 (s / double (b - a) + 1e-20);
}

/** Level of x[a,b) after a zero-phase low-pass (lowHz > 0) or high-pass (highHz > 0). */
double bandDb (const std::vector<float>& x, std::int64_t a, std::int64_t b, double sr, double lowPassHz, double highPassHz)
{
    std::vector<float> y (x.size());
    if (lowPassHz > 0)
    {
        cleanup::zeroPhaseLowPass (x, y, sr, lowPassHz);
        auto y2 = y; cleanup::zeroPhaseLowPass (y2, y, sr, lowPassHz);
    }
    else
    {
        cleanup::zeroPhaseHighPass (x, y, sr, highPassHz);
        auto y2 = y; cleanup::zeroPhaseHighPass (y2, y, sr, highPassHz);
    }
    return rmsDb (y, a, b);
}

/** Samples outside every listed span (plus slack) must be bit-identical. */
std::int64_t changedOutside (const std::vector<float>& a, const std::vector<float>& b,
                             const std::vector<std::pair<std::int64_t, std::int64_t>>& spans)
{
    std::int64_t changed = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        bool inside = false;
        for (auto [s, e] : spans) inside |= std::int64_t (i) >= s && std::int64_t (i) < e;
        if (! inside && a[i] != b[i]) ++changed;
    }
    return changed;
}

int countClicksNear (const AnalysisResult& r, std::int64_t pos, std::int64_t radius, float minStrength)
{
    int c = 0;
    for (const auto& e : r.events)
        if (e.type == EventType::Click && e.strength >= minStrength && e.end > pos - radius && e.start < pos + radius) ++c;
    return c;
}
} // namespace

TEST_CASE ("Click sensitivity maps 0-100 % to a strength threshold")
{
    AnalysisSettings s;
    CHECK (std::isinf (cleanup::clickThreshold (0.0f, s)));
    CHECK_THAT (cleanup::clickThreshold (100.0f, s), WithinAbs (s.clickCandidateStrength, 1e-4));
    CHECK (cleanup::clickThreshold (40.0f, s) > cleanup::clickThreshold (70.0f, s));
}

TEST_CASE ("Fade weight and zero-crossing helpers")
{
    CHECK (cleanup::fadeWeight (50, 100, 200, 20, 20) == 0.0f);
    CHECK_THAT (cleanup::fadeWeight (90, 100, 200, 20, 20), WithinAbs (0.5, 1e-5));
    CHECK (cleanup::fadeWeight (150, 100, 200, 20, 20) == 1.0f);
    CHECK_THAT (cleanup::fadeWeight (210, 100, 200, 20, 20), WithinAbs (0.5, 1e-5));
    CHECK (cleanup::fadeWeight (220, 100, 200, 20, 20) == 0.0f);

    std::vector<float> x (1000);
    for (std::size_t i = 0; i < x.size(); ++i) x[i] = std::sin (2 * std::numbers::pi_v<float> * float (i) / 100.0f + 0.3f);
    const auto z = cleanup::nearestZeroCrossing (x, 440, 30);
    CHECK (std::abs (z - 440) <= 30);
    CHECK ((x[std::size_t (z - 1)] < 0) != (x[std::size_t (z)] < 0));
}

TEST_CASE ("Gap interpolation restores a periodic signal")
{
    const double sr = 48000;
    std::vector<float> clean (4800), x;
    for (std::size_t i = 0; i < clean.size(); ++i)
        clean[i] = 0.5f * std::sin (2 * std::numbers::pi_v<float> * 220.0f * float (i) / float (sr))
                 + 0.2f * std::sin (2 * std::numbers::pi_v<float> * 660.0f * float (i) / float (sr) + 1.0f);
    x = clean;
    for (std::size_t i = 2400; i < 2440; ++i) x[i] = (i % 2) ? 0.9f : -0.9f;   // 40-sample burst

    cleanup::interpolateGap (x, 2400, 2440, sr);
    double err = 0;
    for (std::size_t i = 2400; i < 2440; ++i) err = std::max (err, double (std::abs (x[i] - clean[i])));
    CHECK (err < 0.02);
    for (std::size_t i = 0; i < 2400; ++i) REQUIRE (x[i] == clean[i]);
}

TEST_CASE ("De-click repairs strong clicks and honours sensitivity")
{
    Fixture f;
    const auto* inWord = f.find (EventType::Click, 1.70);
    const auto* inGap = f.find (EventType::Click, 4.20);
    REQUIRE (inWord != nullptr);
    REQUIRE (inGap != nullptr);
    REQUIRE (inWord->context == EventContext::InWord);
    REQUIRE (inGap->context == EventContext::BetweenPhrases);

    SECTION ("defaults repair both test clicks")
    {
        auto doc = allOff();
        doc.cleanup.clickInWordsPercent = 40;
        doc.cleanup.clickBetweenPercent = 70;
        const auto out = f.process (doc);
        const auto again = analysis::analyze (out.channels[0], f.take.sr);
        CHECK (countClicksNear (again, f.at (1.70), f.at (0.005), 6.0f) == 0);
        CHECK (countClicksNear (again, f.at (4.20), f.at (0.005), 6.0f) == 0);
        // Only the click spans changed.
        CHECK (changedOutside (f.original.channels[0], out.channels[0],
                               { { inWord->start, inWord->end }, { inGap->start, inGap->end } }) == 0);
        // The repaired in-word click is now within the waveform's normal range.
        float peak = 0, around = 0;
        for (auto i = inWord->start; i < inWord->end; ++i) peak = std::max (peak, std::abs (out.channels[0][std::size_t (i)]));
        for (auto i = inWord->start - f.at (0.01); i < inWord->start; ++i) around = std::max (around, std::abs (out.channels[0][std::size_t (i)]));
        CHECK (peak < around * 1.5f);
    }

    SECTION ("0 % sensitivity in words leaves the in-word click, gaps still repaired")
    {
        auto doc = allOff();
        doc.cleanup.clickBetweenPercent = 70;
        const auto out = f.process (doc);
        for (auto i = inWord->start; i < inWord->end; ++i)
            REQUIRE (out.channels[0][std::size_t (i)] == f.original.channels[0][std::size_t (i)]);
        CHECK (out.channels[0] != f.original.channels[0]);
    }

    SECTION ("Force repairs a click below the threshold; Bypass keeps one above it")
    {
        auto doc = allOff();
        doc.eventOverrides.push_back ({ EventType::Click, inWord->start, inWord->end, EventAction::Force, 100.0f });
        auto planned = cleanup::plan (f.analysis, doc);
        auto it = std::find_if (planned.begin(), planned.end(), [&] (const auto& p) { return p.event.start == inWord->start && p.event.type == EventType::Click; });
        REQUIRE (it != planned.end());
        CHECK (it->active);
        CHECK (it->overrideIndex == 0);

        doc = allOff();
        doc.cleanup.clickBetweenPercent = 100;
        doc.eventOverrides.push_back ({ EventType::Click, inGap->start + 2, inGap->end - 2, EventAction::Bypass, 100.0f });
        const auto out = f.process (doc);
        for (auto i = inGap->start; i < inGap->end; ++i)
            REQUIRE (out.channels[0][std::size_t (i)] == f.original.channels[0][std::size_t (i)]);
    }
}

TEST_CASE ("Plosive filter removes the low-frequency pop only")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        Fixture f (sr);
        const auto* pop = f.find (EventType::Plosive, 0.80);
        REQUIRE (pop != nullptr);

        auto doc = allOff();
        doc.cleanup.plosivePercent = 80;
        const auto out = f.process (doc);

        const auto& in = f.original.channels[0];
        const auto& o = out.channels[0];
        const double lfBefore = bandDb (in, pop->start, pop->end, sr, 100, 0);
        const double lfAfter = bandDb (o, pop->start, pop->end, sr, 100, 0);
        INFO ("sr " << sr << " LF before " << lfBefore << " after " << lfAfter);
        CHECK (lfAfter < lfBefore - 12.0);

        // The vowel after the pop keeps its level, and nothing outside the processed span changes.
        CHECK_THAT (rmsDb (o, f.at (0.95), f.at (1.25)), WithinAbs (rmsDb (in, f.at (0.95), f.at (1.25)), 0.05));
        CHECK (changedOutside (in, o, { { pop->start - f.at (0.006), pop->end + f.at (0.021) } }) == 0);
    }
}

TEST_CASE ("Breath gain lowers breaths by the set amount with click-free fades")
{
    Fixture f;
    const auto* breath = f.find (EventType::Breath, 0.5);
    REQUIRE (breath != nullptr);

    auto doc = allOff();
    doc.cleanup.breathGainDb = -10;
    const auto out = f.process (doc);
    const auto& in = f.original.channels[0];
    const auto& o = out.channels[0];

    // Middle of the breath: the full gain.
    const auto mid0 = breath->start + breath->length() / 3, mid1 = breath->end - breath->length() / 3;
    CHECK_THAT (rmsDb (o, mid0, mid1) - rmsDb (in, mid0, mid1), WithinAbs (-10.0, 0.1));
    CHECK (changedOutside (in, o, { { breath->start - f.at (0.003), breath->end + f.at (0.003) } }) == 0);

    // No step anywhere: the per-sample gain changes by at most a fade's slope.
    double worst = 0;
    for (auto i = breath->start - f.at (0.003); i < breath->end + f.at (0.003); ++i)
        if (std::abs (in[std::size_t (i)]) > 1e-4f && std::abs (in[std::size_t (i - 1)]) > 1e-4f)
        {
            const double g0 = o[std::size_t (i - 1)] / in[std::size_t (i - 1)], g1 = o[std::size_t (i)] / in[std::size_t (i)];
            worst = std::max (worst, std::abs (g1 - g0));
        }
    CHECK (worst < 0.01);

    SECTION ("per-event amount and bypass")
    {
        doc.eventOverrides.push_back ({ EventType::Breath, breath->start, breath->end, EventAction::Auto, 50.0f });
        const auto half = f.process (doc);
        CHECK_THAT (rmsDb (half.channels[0], mid0, mid1) - rmsDb (in, mid0, mid1), WithinAbs (-5.0, 0.1));

        doc.eventOverrides.back().action = EventAction::Bypass;
        CHECK (f.process (doc).channels[0] == in);
    }
}

TEST_CASE ("De-esser reduces only the high band of sibilants")
{
    Fixture f;
    const auto* s = f.find (EventType::Sibilance, 1.36);
    REQUIRE (s != nullptr);

    auto doc = allOff();
    doc.cleanup.sibilanceGainDb = -6;
    const auto out = f.process (doc);
    const auto& in = f.original.channels[0];
    const auto& o = out.channels[0];
    const double sr = f.take.sr;

    const auto a = s->start + f.at (0.01), b = s->end - f.at (0.01);
    const double hfDrop = bandDb (o, a, b, sr, 0, 6000) - bandDb (in, a, b, sr, 0, 6000);
    INFO ("HF change " << hfDrop);
    CHECK_THAT (hfDrop, WithinAbs (-6.0, 0.7));

    std::vector<std::pair<std::int64_t, std::int64_t>> spans;
    for (const auto& e : f.analysis.events)
        if (e.type == EventType::Sibilance) spans.emplace_back (e.start - f.at (0.005), e.end + f.at (0.005));
    CHECK (spans.size() == 2);
    CHECK (changedOutside (in, o, spans) == 0);
}

TEST_CASE ("De-esser band split leaves content below the crossover alone")
{
    const double sr = 48000;
    const auto n = std::size_t (sr * 0.5);
    std::vector<float> lowTone (n), highTone (n);
    for (std::size_t i = 0; i < n; ++i)
    {
        lowTone[i] = 0.3f * std::sin (2 * std::numbers::pi_v<float> * 300.0f * float (i) / float (sr));
        highTone[i] = 0.3f * std::sin (2 * std::numbers::pi_v<float> * 9000.0f * float (i) / float (sr));
    }
    AudioBuffer audio (1, n, sr);
    for (std::size_t i = 0; i < n; ++i) audio.channels[0][i] = lowTone[i] + highTone[i];

    AnalysisResult r;
    r.sampleRate = sr;
    r.numSamples = std::int64_t (n);
    r.events.push_back ({ EventType::Sibilance, std::int64_t (0.2 * sr), std::int64_t (0.3 * sr), 2.0f, -10.0f, EventContext::InWord });
    auto doc = allOff();
    doc.cleanup.sibilanceGainDb = -12;
    REQUIRE (cleanup::apply (audio, r, doc));

    // Project the middle of the event onto each tone.
    double lowDot = 0, highDot = 0, lowNorm = 0, highNorm = 0;
    for (auto i = std::size_t (0.22 * sr); i < std::size_t (0.28 * sr); ++i)
    {
        lowDot += double (audio.channels[0][i]) * lowTone[i];   lowNorm += double (lowTone[i]) * lowTone[i];
        highDot += double (audio.channels[0][i]) * highTone[i]; highNorm += double (highTone[i]) * highTone[i];
    }
    CHECK_THAT (20 * std::log10 (lowDot / lowNorm), WithinAbs (0.0, 0.1));
    CHECK_THAT (20 * std::log10 (highDot / highNorm), WithinAbs (-12.0, 0.5));
}

TEST_CASE ("Clean-up never introduces new clicks")
{
    Fixture f;
    EditDocument doc;   // all defaults, every module on
    doc.cleanup.breathGainDb = -40;
    doc.cleanup.sibilanceGainDb = -24;
    doc.cleanup.plosivePercent = 100;
    const auto out = f.process (doc);
    const auto again = analysis::analyze (out.channels[0], f.take.sr);

    for (const auto& e : again.events)
        if (e.type == EventType::Click && e.strength >= 4.0f)
        {
            INFO ("new click at " << double (e.start) / f.take.sr << " s, strength " << e.strength);
            CHECK (countClicksNear (f.analysis, e.start, f.at (0.003), 2.5f) > 0);
        }
}

TEST_CASE ("Clean-up processes every channel of a stereo take")
{
    Fixture f;
    AudioBuffer stereo (2, f.original.numSamples(), f.take.sr);
    stereo.channels[0] = f.original.channels[0];
    stereo.channels[1] = f.original.channels[0];
    for (auto& v : stereo.channels[1]) v *= 0.5f;

    EditDocument doc;
    REQUIRE (cleanup::apply (stereo, f.analysis, doc));
    for (std::size_t i = 0; i < stereo.numSamples(); ++i)
        REQUIRE_THAT (stereo.channels[1][i], WithinAbs (stereo.channels[0][i] * 0.5f, 1e-6));
    CHECK (stereo.channels[0] != f.original.channels[0]);
}

TEST_CASE ("Cancelled clean-up stops early")
{
    Fixture f;
    auto out = f.original;
    CHECK_FALSE (cleanup::apply (out, f.analysis, EditDocument {}, [] { return true; }));
}

TEST_CASE ("Event overrides survive serialization and re-attach after small boundary moves")
{
    EditDocument doc;
    doc.eventOverrides.push_back ({ EventType::Breath, 100, 900, EventAction::Bypass, 100.0f });
    doc.eventOverrides.push_back ({ EventType::Click, 5000, 5040, EventAction::Force, 150.0f });
    const auto back = EditDocument::deserialize (doc.serialize());
    REQUIRE (back.has_value());
    CHECK (*back == doc);

    Event moved { EventType::Breath, 120, 880, 1.0f, -40.0f, EventContext::BetweenPhrases };
    CHECK (cleanup::findOverride (moved, doc.eventOverrides) == 0);
    Event otherType { EventType::Sibilance, 120, 880, 1.0f, -40.0f, EventContext::InWord };
    CHECK (cleanup::findOverride (otherType, doc.eventOverrides) == -1);
}
