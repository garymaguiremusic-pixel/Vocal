#include <limits>
#include <atomic>
#include <thread>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "TestSignals.h"
#include "vocalcore/analysis/AnalysisEngine.h"

#include <algorithm>

using namespace vc;

namespace
{
const Event* findEvent (const AnalysisResult& r, EventType type, double atSec, double toleranceSec, float minStrength = 0.0f)
{
    for (const auto& e : r.events)
    {
        const double s = double (e.start) / r.sampleRate, en = double (e.end) / r.sampleRate;
        if (e.type == type && e.strength >= minStrength && atSec >= s - toleranceSec && atSec <= en + toleranceSec)
            return &e;
    }
    return nullptr;
}

std::size_t countEvents (const AnalysisResult& r, EventType type, float minStrength = 0.0f)
{
    return std::size_t (std::count_if (r.events.begin(), r.events.end(),
                                       [&] (const Event& e) { return e.type == type && e.strength >= minStrength; }));
}

double sec (std::int64_t s, double sr) { return double (s) / sr; }
}

TEST_CASE ("Shared analysis finds every planted event in the reference take")
{
    const double sr = GENERATE (44100.0, 48000.0, 96000.0);
    CAPTURE (sr);
    testsig::ReferenceTake take (sr);
    const auto r = analysis::analyze (take.audio, sr);

    SECTION ("breath")
    {
        const auto* b = findEvent (r, EventType::Breath, 0.5, 0.0);
        REQUIRE (b != nullptr);
        CHECK (sec (b->start, sr) < 0.40);
        CHECK (sec (b->end, sr) > 0.60);
        CHECK (b->context == EventContext::BetweenPhrases);
        CHECK (countEvents (r, EventType::Breath) == 1);
    }
    SECTION ("plosive")
    {
        const auto* p = findEvent (r, EventType::Plosive, 0.805, 0.01);
        REQUIRE (p != nullptr);
        CHECK (std::abs (sec (p->start, sr) - 0.80) < 0.01);
        CHECK (sec (p->end, sr) - sec (p->start, sr) < 0.15);
        CHECK (countEvents (r, EventType::Plosive) == 1);
    }
    SECTION ("sibilants")
    {
        CHECK (findEvent (r, EventType::Sibilance, 1.375, 0.0) != nullptr);
        CHECK (findEvent (r, EventType::Sibilance, 3.475, 0.0) != nullptr);   // 8 dB quieter one too
        CHECK (countEvents (r, EventType::Sibilance) == 2);
    }
    SECTION ("clicks: clear ones are strong, everything else is weak")
    {
        const auto* inWord = findEvent (r, EventType::Click, 1.70, 0.002, 10.0f);
        const auto* inGap = findEvent (r, EventType::Click, 4.20, 0.002, 10.0f);
        REQUIRE (inWord != nullptr);
        REQUIRE (inGap != nullptr);
        CHECK (inWord->context == EventContext::InWord);
        CHECK (inGap->context == EventContext::BetweenPhrases);
        CHECK (inWord->length() < std::int64_t (0.005 * sr));
        CHECK (countEvents (r, EventType::Click, 10.0f) == 2);
    }
    SECTION ("phrases, words and loudness")
    {
        REQUIRE (r.phrases.size() == 2);
        CHECK (std::abs (sec (r.phrases[0].start, sr) - 0.80) < 0.03);
        CHECK (std::abs (sec (r.phrases[0].end, sr) - 2.00) < 0.03);
        CHECK (std::abs (sec (r.phrases[1].start, sr) - 2.70) < 0.03);
        CHECK (r.words.size() >= 3);
        CHECK (r.syllables.size() >= r.words.size());

        const float diff = r.phrases[0].loudnessLufs - r.phrases[1].loudnessLufs;
        CHECK (diff > 8.5f);
        CHECK (diff < 11.0f);
        CHECK (std::abs (r.noiseFloorDb - -66.0f) < 5.0f);
    }
    SECTION ("tracks cover the whole take with no lag")
    {
        CHECK (r.frames.size() * std::size_t (r.frames.hopSamples) >= take.audio.size());
        CHECK (r.shortTermLufs.size() == r.frames.size());
        // Centred windows: loudness rises before the phrase, not after it.
        const auto atOnset = r.hopOf (std::int64_t (0.82 * sr));
        CHECK (r.momentaryLufs[atOnset] > r.momentaryLufs[r.hopOf (std::int64_t (0.2 * sr))] + 10.0f);
    }
    SECTION ("events are sorted and inside the take")
    {
        CHECK (std::is_sorted (r.events.begin(), r.events.end(), [] (auto& a, auto& b) { return a.start < b.start; }));
        for (const auto& e : r.events)
        {
            CHECK (e.start >= 0);
            CHECK (e.end <= r.numSamples);
            CHECK (e.end > e.start);
        }
    }
}

TEST_CASE ("Click detection ignores glottal pulses in clean vowels, low and high")
{
    const double f0 = GENERATE (90.0, 150.0, 330.0);
    CAPTURE (f0);
    const double sr = 48000;
    std::vector<float> x (std::size_t (2.0 * sr), 0.0f);
    testsig::addFloor (x, -70.0f);
    testsig::addVowel (x, sr, 0.3, 1.4, f0, -10.0f);

    const auto r = analysis::analyze (x, sr);
    CHECK (countEvents (r, EventType::Click, 8.0f) == 0);
    CHECK (countEvents (r, EventType::Plosive) == 0);
    CHECK (countEvents (r, EventType::Breath) == 0);
    CHECK (countEvents (r, EventType::Sibilance) == 0);
    CHECK (r.phrases.size() == 1);
}

TEST_CASE ("Analysis is safe on silence, steady noise and tiny inputs")
{
    const double sr = 48000;

    SECTION ("digital silence")
    {
        std::vector<float> x (std::size_t (sr), 0.0f);
        const auto r = analysis::analyze (x, sr);
        CHECK (r.events.empty());
        CHECK (r.phrases.empty());
    }
    SECTION ("steady white noise is not voice")
    {
        std::vector<float> x (std::size_t (2 * sr), 0.0f);
        testsig::addFloor (x, -30.0f, 5);
        const auto r = analysis::analyze (x, sr);
        CHECK (r.phrases.empty());
        CHECK (countEvents (r, EventType::Plosive) == 0);
        CHECK (countEvents (r, EventType::Click, 10.0f) == 0);
    }
    SECTION ("empty and very short inputs")
    {
        CHECK (analysis::analyze ({}, sr).frames.size() == 0);
        std::vector<float> x (100, 0.1f);
        const auto r = analysis::analyze (x, sr);
        CHECK (r.numSamples == 100);
    }
}

TEST_CASE ("AnalysisEngine caches by content and settings, and invalidates")
{
    testsig::ReferenceTake take;
    AudioBuffer buf (2, take.audio.size(), take.sr);
    buf.channels[0] = take.audio;
    buf.channels[1] = take.audio;

    AnalysisEngine engine;
    const auto a = engine.analyze (buf);
    const auto b = engine.analyze (buf);
    REQUIRE (a != nullptr);
    CHECK (a == b);                         // same shared result
    CHECK (engine.runs() == 1);

    AnalysisSettings other;
    other.sibilanceHfRatio = 0.5f;
    CHECK (engine.analyze (buf, other) != a);
    CHECK (engine.runs() == 2);

    engine.getCache().invalidateContent (a->contentHash);
    CHECK (engine.getCache().size() == 0);
    CHECK (engine.analyze (buf) != a);
    CHECK (engine.runs() == 3);

    buf.channels[0][1000] += 0.01f;         // any sample change is new content
    engine.analyze (buf);
    CHECK (engine.runs() == 4);
}

TEST_CASE ("Analysis reports monotonic progress and can be cancelled")
{
    testsig::ReferenceTake take;
    AudioBuffer buf (1, take.audio.size(), take.sr);
    buf.channels[0] = take.audio;

    std::vector<float> progress;
    AnalysisEngine engine;
    engine.analyze (buf, {}, { [&] (float p) { progress.push_back (p); }, {} });
    REQUIRE (! progress.empty());
    CHECK (std::is_sorted (progress.begin(), progress.end()));
    CHECK (progress.back() == 1.0f);

    AnalysisEngine engine2;
    int calls = 0;
    const auto cancelled = engine2.analyze (buf, {}, { {}, [&] { return ++calls > 3; } });
    CHECK (cancelled == nullptr);
    CHECK (engine2.getCache().size() == 0);
}

TEST_CASE ("spanLoudness excludes detected events")
{
    testsig::ReferenceTake take;
    const auto r = analysis::analyze (take.audio, take.sr);
    // Word with the "s": loudness with the sibilant excluded differs from raw.
    const auto s = std::int64_t (0.82 * take.sr), e = std::int64_t (1.45 * take.sr);
    CHECK (analysis::spanLoudness (r, s, e, true) != analysis::spanLoudness (r, s, e, false));
}

TEST_CASE ("Frame features are identical for any thread count, and cancel from the calling thread")
{
    // Long enough (40 s) to be split over several threads.
    testsig::ReferenceTake take (48000.0);
    std::vector<float> mono;
    while (mono.size() < std::size_t (40 * 48000)) mono.insert (mono.end(), take.audio.begin(), take.audio.end());

    vc::analysis::Hooks one;   one.maxThreads = 1;
    vc::analysis::Hooks three; three.maxThreads = 3;
    const auto a = vc::analysis::computeFrames (mono, 48000.0, one);
    const auto b = vc::analysis::computeFrames (mono, 48000.0, three);
    REQUIRE (a.rmsDb.size() == b.rmsDb.size());
    CHECK (a.rmsDb == b.rmsDb);
    CHECK (a.hfRatio == b.hfRatio);
    CHECK (a.lfRatio == b.lfRatio);
    CHECK (a.flatness == b.flatness);
    CHECK (a.periodicity == b.periodicity);

    // Cancelling stops every thread and returns an empty track. The cancel
    // callback is only called from this thread.
    const auto caller = std::this_thread::get_id();
    std::atomic<int> calls { 0 };
    bool otherThread = false;
    vc::analysis::Hooks cancel;
    cancel.maxThreads = 3;
    cancel.shouldCancel = [&] { otherThread |= std::this_thread::get_id() != caller; return ++calls > 3; };
    const auto c = vc::analysis::computeFrames (mono, 48000.0, cancel);
    CHECK (c.rmsDb.empty());
    CHECK_FALSE (otherThread);
}

TEST_CASE ("AudioBuffer::sanitize replaces NaN and Inf, and analysis of the result is finite")
{
    testsig::ReferenceTake take (48000.0);
    vc::AudioBuffer audio (1, take.audio.size(), 48000.0);
    audio.channels[0] = take.audio;
    for (std::size_t i = 50000; i < 50100; ++i)
        audio.channels[0][i] = (i & 1) ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    CHECK (audio.sanitize() == 100);
    CHECK (audio.sanitize() == 0);
    const auto r = vc::analysis::analyze (audio.mixToMono(), 48000.0);
    CHECK (std::isfinite (r.integratedLufs));
    for (float v : r.frames.rmsDb) REQUIRE (std::isfinite (v));
}
