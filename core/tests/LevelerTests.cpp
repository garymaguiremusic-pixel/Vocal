#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "TestSignals.h"
#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/level/Leveler.h"
#include "vocalcore/render/TakeRenderer.h"

#include <algorithm>

using namespace vc;
using Catch::Matchers::WithinAbs;

namespace
{
struct Fixture
{
    testsig::ReferenceTake take;
    AudioBuffer original;
    AnalysisResult analysis;

    Fixture() : original (1, take.audio.size(), take.sr)
    {
        original.channels[0] = take.audio;
        analysis = analysis::analyze (take.audio, take.sr);
    }

    // Clean-up is switched off here: these tests measure the leveler alone
    // (lowering breaths also lowers the re-analysed noise floor, which moves
    // the measured phrase boundaries).
    AnalysisResult renderAndReanalyse (EditDocument doc) const
    {
        doc.cleanup = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, doc.cleanup.outputGainDb };
        auto out = render::renderTake (original, analysis, doc);
        REQUIRE (out.has_value());
        return analysis::analyze (out->audio.channels[0], take.sr);
    }

    std::int64_t at (double sec) const { return std::int64_t (sec * take.sr); }
};

float maxGainIn (const GainCurve& c, std::int64_t a, std::int64_t b)
{
    float m = -1e9f;
    for (auto s = a; s < b; s += c.hopSamples) m = std::max (m, c.atSample (s));
    return m;
}
}

TEST_CASE ("Leveler brings phrases to the target loudness")
{
    Fixture f;
    EditDocument doc;
    doc.leveler = { -20.0f, 24.0f, 0.0f, 0.0f, true };   // phrase level, no preserved dynamics

    const auto out = f.renderAndReanalyse (doc);
    REQUIRE (out.phrases.size() == 2);
    // Before: ~9 LU apart. After: both near the target.
    CHECK_THAT (out.phrases[0].loudnessLufs, WithinAbs (-20.0, 1.0));
    CHECK_THAT (out.phrases[1].loudnessLufs, WithinAbs (-20.0, 1.0));
}

TEST_CASE ("Preserve dynamics keeps that share of the original contrast")
{
    Fixture f;
    const float before = f.analysis.phrases[0].loudnessLufs - f.analysis.phrases[1].loudnessLufs;

    EditDocument doc;
    doc.leveler = { -20.0f, 24.0f, 0.0f, 50.0f, true };
    const auto out = f.renderAndReanalyse (doc);
    const float after = out.phrases[0].loudnessLufs - out.phrases[1].loudnessLufs;
    CHECK_THAT (after, WithinAbs (before * 0.5, 1.0));

    doc.leveler.preservePercent = 100.0f;
    const auto full = f.renderAndReanalyse (doc);
    CHECK_THAT (full.phrases[0].loudnessLufs - full.phrases[1].loudnessLufs, WithinAbs (before, 0.5));
}

TEST_CASE ("Range limits the gain in both directions")
{
    Fixture f;
    LevelerSettings s { 0.0f, 6.0f, 0.0f, 0.0f, true };   // target far above: wants +20 dB
    const auto up = level::automaticCurve (f.analysis, s);
    CHECK (*std::max_element (up.gainDb.begin(), up.gainDb.end()) <= 6.0f + 1e-4f);

    s.targetLufs = -60.0f;                                // wants a big cut
    const auto down = level::automaticCurve (f.analysis, s);
    CHECK (*std::min_element (down.gainDb.begin(), down.gainDb.end()) >= -6.0f - 1e-4f);
}

TEST_CASE ("Breaths, sibilants, plosives and noise are never boosted")
{
    Fixture f;
    for (float speed : { 0.0f, 50.0f, 100.0f })
    {
        CAPTURE (speed);
        const auto c = level::automaticCurve (f.analysis, { -6.0f, 24.0f, speed, 0.0f, true });   // big boost wanted
        CHECK (maxGainIn (c, f.at (1.0), f.at (1.25)) > 6.0f);           // the voice is boosted...
        for (const auto& e : f.analysis.events)
            if (e.type != EventType::Click)
            {
                CAPTURE (toString (e.type), e.start);
                CHECK (maxGainIn (c, e.start, e.end) <= 1e-4f);           // ...these are not
            }
        CHECK (maxGainIn (c, f.at (4.3), f.at (4.55)) <= 1e-4f);          // trailing room noise
        CHECK (maxGainIn (c, f.at (4.1), f.at (4.3)) <= 1e-4f);           // a loud click between phrases
        CHECK (maxGainIn (c, f.at (2.1), f.at (2.6)) <= 1e-4f);           // the gap between phrases
    }
}

TEST_CASE ("Gain reaches its value before the phrase starts (no lag)")
{
    Fixture f;
    const auto c = level::automaticCurve (f.analysis, { -20.0f, 24.0f, 0.0f, 0.0f, true });
    const float inside = c.atSample (f.at (3.0));
    CHECK_THAT (c.atSample (f.at (2.71)), WithinAbs (inside, 1.0));
}

TEST_CASE ("Speed selects phrase, word or syllable levelling and smoothing")
{
    CHECK (level::granularityForSpeed (0) == level::Granularity::Phrase);
    CHECK (level::granularityForSpeed (50) == level::Granularity::Word);
    CHECK (level::granularityForSpeed (100) == level::Granularity::Syllable);
    CHECK_THAT (level::smoothingSecondsForSpeed (0), WithinAbs (0.25, 1e-9));
    CHECK_THAT (level::smoothingSecondsForSpeed (100), WithinAbs (0.01, 1e-9));
}

TEST_CASE ("Rendering is click-free: gain moves smoothly between samples")
{
    GainCurve c;
    c.hopSamples = 240;
    c.gainDb = { 0, 0, 12, 12, -12, -12, 0 };   // deliberately abrupt steps
    AudioBuffer ones (1, 240 * 7, 48000);
    std::fill (ones.channels[0].begin(), ones.channels[0].end(), 1.0f);
    render::applyGainCurve (ones, c);

    float worst = 0;
    for (std::size_t i = 1; i < ones.channels[0].size(); ++i)
        worst = std::max (worst, std::abs (ones.channels[0][i] - ones.channels[0][i - 1]));
    // Even a 24 dB swing within one 5 ms hop changes gain by < 2 % per sample.
    CHECK (worst < 0.02f);
}

TEST_CASE ("Draw, lock and reset overrides")
{
    Fixture f;
    const int hop = f.analysis.frames.hopSamples;
    LevelerSettings s { -20.0f, 24.0f, 0.0f, 0.0f, true };
    const auto autoCurve = level::automaticCurve (f.analysis, s);

    SECTION ("draw sets the curve under the stroke, with crossfaded edges")
    {
        const auto o = level::drawOverride ({}, hop, { { f.at (1.0), -3.0f }, { f.at (1.2), -3.0f } });
        REQUIRE (o.size() == 1);
        const auto fin = level::finalCurve (autoCurve, o);
        CHECK_THAT (fin.atSample (f.at (1.1)), WithinAbs (-3.0, 1e-4));
        CHECK_THAT (fin.atSample (f.at (1.5)), WithinAbs (autoCurve.atSample (f.at (1.5)), 1e-4));
        // First hop is only partly blended (no step at the edge).
        const auto edge = std::size_t (o[0].start / hop);
        CHECK (std::abs (fin.gainDb[edge] - autoCurve.gainDb[edge]) < std::abs (-3.0f - autoCurve.gainDb[edge]));
    }
    SECTION ("a new stroke replaces the overlapping part of an older one")
    {
        auto o = level::drawOverride ({}, hop, { { f.at (1.0), -3.0f }, { f.at (1.4), -3.0f } });
        o = level::drawOverride (o, hop, { { f.at (1.1), 4.0f }, { f.at (1.2), 4.0f } });
        REQUIRE (o.size() == 3);   // left piece, new stroke, right piece
        CHECK (std::is_sorted (o.begin(), o.end(), [] (auto& a, auto& b) { return a.start < b.start; }));
        for (std::size_t i = 1; i < o.size(); ++i) CHECK (o[i - 1].end() <= o[i].start);
        const auto fin = level::finalCurve (autoCurve, o);
        CHECK_THAT (fin.atSample (f.at (1.15)), WithinAbs (4.0, 1e-4));
        CHECK_THAT (fin.atSample (f.at (1.35)), WithinAbs (-3.0, 1e-4));
    }
    SECTION ("lock freezes a range while the automatic curve changes")
    {
        const auto fin = level::finalCurve (autoCurve, {});
        const auto o = level::lockRange ({}, fin, f.at (0.8), f.at (2.0));
        REQUIRE (o.size() == 1);
        CHECK (o[0].locked);

        LevelerSettings louder = s;
        louder.targetLufs = -12.0f;
        const auto changed = level::finalCurve (level::automaticCurve (f.analysis, louder), o);
        CHECK_THAT (changed.atSample (f.at (1.2)), WithinAbs (fin.atSample (f.at (1.2)), 1e-4));      // locked
        CHECK (changed.atSample (f.at (3.0)) > fin.atSample (f.at (3.0)) + 5.0f);                       // not locked
    }
    SECTION ("reset returns a span to automatic")
    {
        auto o = level::drawOverride ({}, hop, { { f.at (1.0), -3.0f }, { f.at (1.4), -3.0f } });
        o = level::resetRange (o, hop, f.at (1.1), f.at (1.2));
        REQUIRE (o.size() == 2);
        const auto fin = level::finalCurve (autoCurve, o);
        CHECK_THAT (fin.atSample (f.at (1.15)), WithinAbs (autoCurve.atSample (f.at (1.15)), 1e-4));
        CHECK (level::resetRange (o, hop, 0, f.at (4.6)).empty());
    }
    SECTION ("overrides survive serialisation")
    {
        EditDocument doc;
        doc.gainOverrides = level::drawOverride ({}, hop, { { f.at (1.0), -3.0f }, { f.at (1.4), 2.0f } });
        doc.gainOverrides = level::lockRange (doc.gainOverrides, autoCurve, f.at (3.0), f.at (3.2));
        const auto back = EditDocument::deserialize (doc.serialize());
        REQUIRE (back.has_value());
        CHECK (*back == doc);
    }
}
