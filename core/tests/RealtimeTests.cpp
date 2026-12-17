#include <limits>
#include <catch2/catch_test_macros.hpp>

#include "TestSignals.h"
#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/cleanup/Cleanup.h"
#include "vocalcore/dsp/FFT.h"
#include "vocalcore/dsp/KWeighting.h"
#include "vocalcore/rt/RealtimeChain.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <new>
#include <random>

//==============================================================================
// Allocation counter: every heap allocation and free in this test binary goes
// through here; only those made while `counting` is set on this thread count.
namespace
{
thread_local bool counting = false;
std::atomic<int> heapCalls { 0 };

void* countedAlloc (std::size_t n)
{
    if (counting) heapCalls.fetch_add (1);
    if (auto* p = std::malloc (n > 0 ? n : 1)) return p;
    throw std::bad_alloc();
}
void countedFree (void* p) noexcept
{
    if (counting && p != nullptr) heapCalls.fetch_add (1);
    std::free (p);
}

struct CountHeapCalls
{
    CountHeapCalls() { heapCalls = 0; counting = true; }
    ~CountHeapCalls() { counting = false; }
    int calls() const { return heapCalls.load(); }
};
} // namespace

void* operator new (std::size_t n) { return countedAlloc (n); }
void* operator new[] (std::size_t n) { return countedAlloc (n); }
void operator delete (void* p) noexcept { countedFree (p); }
void operator delete[] (void* p) noexcept { countedFree (p); }
void operator delete (void* p, std::size_t) noexcept { countedFree (p); }
void operator delete[] (void* p, std::size_t) noexcept { countedFree (p); }

//==============================================================================
using namespace vc;

namespace
{
using Channels = std::vector<std::vector<float>>;

rt::Settings neutral()
{
    rt::Settings s;
    s.leveler.enabled = false;
    s.cleanup.breathGainDb = 0;
    s.cleanup.sibilanceGainDb = 0;
    s.cleanup.plosivePercent = 0;
    s.cleanup.clickInWordsPercent = 0;
    s.cleanup.clickBetweenPercent = 0;
    s.restore = {};
    return s;
}

/** Runs the chain over the whole signal in blocks (sizes from `nextBlock`). */
template <typename BlockFn>
Channels run (rt::Chain& chain, Channels audio, BlockFn nextBlock, const Channels* sidechain = nullptr)
{
    const auto n = audio[0].size();
    std::vector<float*> ptrs (audio.size());
    std::vector<const float*> sc (sidechain ? sidechain->size() : 0);
    for (std::size_t pos = 0; pos < n;)
    {
        const auto len = std::min (n - pos, std::size_t (nextBlock()));
        for (std::size_t c = 0; c < audio.size(); ++c) ptrs[c] = audio[c].data() + pos;
        for (std::size_t c = 0; c < sc.size(); ++c) sc[c] = (*sidechain)[c].data() + pos;
        chain.process (ptrs.data(), int (ptrs.size()), int (len), sc.empty() ? nullptr : sc.data(), int (sc.size()));
        pos += len;
    }
    return audio;
}

Channels runFixed (rt::Chain& chain, const Channels& audio, int block, const Channels* sidechain = nullptr)
{
    return run (chain, audio, [block] { return block; }, sidechain);
}

/** The output with the chain's latency removed (same length, zero-padded at the end). */
std::vector<float> aligned (const std::vector<float>& out, int latency)
{
    std::vector<float> a (out.size(), 0.0f);
    for (std::size_t i = std::size_t (latency); i < out.size(); ++i) a[i - std::size_t (latency)] = out[i];
    return a;
}

/** Input padded with silence so the delayed output covers all of it. */
Channels padded (std::vector<float> x, double sr, double seconds = 0.2)
{
    x.resize (x.size() + std::size_t (sr * seconds), 0.0f);
    return { x };
}

double rmsDb (const std::vector<float>& x, std::int64_t a, std::int64_t b)
{
    double s = 0;
    for (auto i = a; i < b; ++i) s += double (x[std::size_t (i)]) * x[std::size_t (i)];
    return 10.0 * std::log10 (s / double (b - a) + 1e-20);
}

double bandDb (const std::vector<float>& x, std::int64_t a, std::int64_t b, double sr, double lowPassHz, double highPassHz)
{
    std::vector<float> y (x.size()), y2 (x.size());
    if (lowPassHz > 0) { cleanup::zeroPhaseLowPass (x, y2, sr, lowPassHz); cleanup::zeroPhaseLowPass (y2, y, sr, lowPassHz); }
    else { cleanup::zeroPhaseHighPass (x, y2, sr, highPassHz); cleanup::zeroPhaseHighPass (y2, y, sr, highPassHz); }
    return rmsDb (y, a, b);
}

/** Approximate loudness (K-weighted mean square, mono) of x[a,b). */
double kLoudness (const std::vector<float>& x, std::int64_t a, std::int64_t b, double sr)
{
    dsp::KWeighting k (sr);
    double s = 0;
    for (std::int64_t i = 0; i < b; ++i)
    {
        const float y = k.process (x[std::size_t (i)]);
        if (i >= a) s += double (y) * y;
    }
    return dsp::meanSquareToLufs (s / double (b - a));
}

int strongClicksNear (const std::vector<float>& x, double sr, double sec)
{
    const auto r = analysis::analyze (x, sr);
    const auto pos = std::int64_t (sec * sr), radius = std::int64_t (0.005 * sr);
    int c = 0;
    for (const auto& e : r.events)
        if (e.type == EventType::Click && e.strength >= 6.0f && e.end > pos - radius && e.start < pos + radius) ++c;
    return c;
}

/** Phrases of sung vowels: (start, duration, level dB). */
std::vector<float> phrases (double sr, double totalSec, std::initializer_list<std::tuple<double, double, float>> list, float floorDb = -70.0f)
{
    std::vector<float> x (std::size_t (totalSec * sr), 0.0f);
    testsig::addFloor (x, floorDb);
    int seed = 1;
    for (auto [start, dur, db] : list)
        testsig::addVowel (x, sr, start, dur, 196.0 + 20.0 * seed, db, seed), ++seed;
    return x;
}
} // namespace

//==============================================================================
TEST_CASE ("Real-time chain: neutral settings are a pure delay of the reported latency")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("sample rate " << sr);
        testsig::ReferenceTake take (sr);
        rt::Chain chain;
        chain.prepare (sr, 512, 2);
        chain.setSettings (neutral());
        const int latency = chain.latencySamples();
        CHECK (latency > 0);
        CHECK (double (latency) / sr < 0.05);   // under 50 ms at every rate

        auto right = take.audio;
        for (auto& v : right) v *= -0.5f;
        Channels in { take.audio, right };
        for (auto& c : in) c.resize (c.size() + std::size_t (latency), 0.0f);
        const auto out = runFixed (chain, in, 512);

        for (std::size_t c = 0; c < 2; ++c)
        {
            float worst = 0.0f;
            for (std::size_t i = 0; i < take.audio.size(); ++i)
                worst = std::max (worst, std::abs (out[c][i + std::size_t (latency)] - in[c][i]));
            CHECK (worst < 1e-5f);
        }
    }
}

TEST_CASE ("Real-time chain: process() never allocates or frees")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("sample rate " << sr);
        testsig::ReferenceTake take (sr);
        rt::Chain chain;
        chain.prepare (sr, 1024, 2);

        auto s = rt::Settings {};
        s.restore = { 60.0f, 60.0f };
        s.useSidechain = true;
        chain.setSettings (s);

        Channels in { take.audio, take.audio }, sc { take.audio, take.audio };
        std::vector<float*> ptrs (2);
        std::vector<const float*> scPtrs (2);

        int calls = 0;
        {
            CountHeapCalls guard;
            for (std::size_t pos = 0; pos + 1024 <= in[0].size(); pos += 1024)
            {
                for (std::size_t c = 0; c < 2; ++c) { ptrs[c] = in[c].data() + pos; scPtrs[c] = sc[c].data() + pos; }
                s.delta = (pos / 1024) % 50 == 49;                   // toggles settings mid-stream
                s.cleanup.plosivePercent = float ((pos / 1024) % 100);
                chain.setSettings (s);
                chain.process (ptrs.data(), 2, 1024, scPtrs.data(), 2);
                (void) chain.meters();
            }
            calls = guard.calls();
        }
        CHECK (calls == 0);
    }
}

TEST_CASE ("Real-time chain: output does not depend on the host block size")
{
    testsig::ReferenceTake take;
    auto s = rt::Settings {};
    s.restore = { 50.0f, 50.0f };

    auto process = [&] (auto blocks)
    {
        rt::Chain chain;
        chain.prepare (take.sr, 4096, 1);
        chain.setSettings (s);
        return run (chain, padded (take.audio, take.sr), blocks)[0];
    };

    const auto ref = process ([] { return 512; });
    const auto small = process ([] { return 64; });
    std::mt19937 rng (7);
    std::uniform_int_distribution<int> d (1, 3000);
    const auto random = process ([&] { return d (rng); });

    float worst = 0.0f;
    for (std::size_t i = 0; i < ref.size(); ++i)
        worst = std::max ({ worst, std::abs (ref[i] - small[i]), std::abs (ref[i] - random[i]) });
    CHECK (worst == 0.0f);
}

TEST_CASE ("Real-time clean-up on the reference take")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("sample rate " << sr);
        testsig::ReferenceTake take (sr);
        auto at = [sr] (double sec) { return std::int64_t (sec * sr); };

        rt::Chain chain;
        chain.prepare (sr, 512, 1);
        auto s = neutral();
        s.cleanup = CleanupSettings {};   // defaults: breath -10, sibilance -4, plosive 80, clicks 40/70
        chain.setSettings (s);
        const auto out = aligned (runFixed (chain, padded (take.audio, sr), 512)[0], chain.latencySamples());
        const auto& in = take.audio;

        // Breath (0.30-0.70): lowered by most of the set 10 dB once engaged.
        CHECK (rmsDb (in, at (0.42), at (0.62)) - rmsDb (out, at (0.42), at (0.62)) > 6.0);

        // Sibilant (1.30-1.45): high band lowered, by no more than the setting.
        const double hiBefore = bandDb (in, at (1.33), at (1.42), sr, 0, 6000);
        const double hiAfter = bandDb (out, at (1.33), at (1.42), sr, 0, 6000);
        CHECK (hiBefore - hiAfter > 2.5);
        CHECK (hiBefore - hiAfter < 4.5);

        // Plosive (0.80): low end of the pop strongly reduced.
        CHECK (bandDb (in, at (0.80), at (0.85), sr, 120, 0) - bandDb (out, at (0.80), at (0.85), sr, 120, 0) > 6.0);

        // Vowel body untouched (within 0.5 dB).
        CHECK (std::abs (rmsDb (in, at (0.95), at (1.25)) - rmsDb (out, at (0.95), at (1.25))) < 0.5);
        CHECK (std::abs (rmsDb (in, at (2.85), at (3.30)) - rmsDb (out, at (2.85), at (3.30))) < 0.5);

        // Both test clicks repaired (in-word 1.70 at 40 %, between phrases 4.20 at 70 %).
        CHECK (strongClicksNear (in, sr, 1.70) == 1);
        CHECK (strongClicksNear (in, sr, 4.20) == 1);
        CHECK (strongClicksNear (out, sr, 1.70) == 0);
        CHECK (strongClicksNear (out, sr, 4.20) == 0);
        CHECK (chain.meters().clicksRepaired >= 2);
        CHECK (chain.meters().clicksRepaired <= 4);
    }
}

TEST_CASE ("Real-time rider evens out phrase levels and never boosts gaps")
{
    const double sr = 48000.0;
    auto at = [sr] (double sec) { return std::int64_t (sec * sr); };
    // Loud phrase, gap, phrase 10 dB quieter, gap, loud again.
    const auto x = phrases (sr, 7.0, { { 0.5, 1.5, -14.0f }, { 2.5, 1.5, -24.0f }, { 4.5, 1.5, -14.0f } }, -60.0f);

    rt::Chain chain;
    chain.prepare (sr, 512, 1);
    auto s = neutral();
    s.leveler = { -30.0f, 12.0f, 50.0f, 0.0f, true };   // both phrases reachable within the 12 dB range
    chain.setSettings (s);
    const auto out = aligned (runFixed (chain, padded (x, sr), 512)[0], chain.latencySamples());

    const double loudIn = kLoudness (x, at (1.0), at (1.9), sr), quietIn = kLoudness (x, at (3.0), at (3.9), sr);
    const double loudOut = kLoudness (out, at (1.0), at (1.9), sr), quietOut = kLoudness (out, at (3.0), at (3.9), sr);
    CHECK (loudIn - quietIn > 9.0);
    CHECK (std::abs (loudOut - quietOut) < 2.0);
    CHECK (std::abs (loudOut - -30.0) < 2.0);
    CHECK (std::abs (quietOut - -30.0) < 2.0);

    // Gaps between phrases: never louder than the input.
    CHECK (rmsDb (out, at (2.15), at (2.4)) <= rmsDb (x, at (2.15), at (2.4)) + 0.5);
    CHECK (rmsDb (out, at (4.15), at (4.4)) <= rmsDb (x, at (4.15), at (4.4)) + 0.5);
}

TEST_CASE ("Real-time rider follows the sidechain")
{
    const double sr = 48000.0;
    auto at = [sr] (double sec) { return std::int64_t (sec * sr); };
    // A steady vocal over a backing track that gets 6 dB louder halfway.
    std::vector<float> x (std::size_t (8.0 * sr), 0.0f);
    testsig::addFloor (x, -70.0f);
    for (int k = 0; k < 8; ++k) testsig::addVowel (x, sr, 0.2 + k, 0.75, 220, -18.0f, k + 1);

    std::vector<float> music (x.size(), 0.0f);
    testsig::addNoise (music, sr, 0.0, 4.0, 80, 8000, -30.0f, 3);
    testsig::addNoise (music, sr, 4.0, 4.0, 80, 8000, -24.0f, 4);
    const Channels sc { music };

    rt::Chain chain;
    chain.prepare (sr, 512, 1);
    auto s = neutral();
    s.leveler = { -18.0f, 12.0f, 50.0f, 0.0f, true };
    s.useSidechain = true;
    s.sidechainOffsetDb = 3.0f;
    chain.setSettings (s);
    // First 6 s: the meter then shows the backing track's recent loudness.
    Channels first { std::vector<float> (x.begin(), x.begin() + at (6.0)) }, scFirst { std::vector<float> (music.begin(), music.begin() + at (6.0)) };
    runFixed (chain, first, 512, &scFirst);
    CHECK (std::abs (chain.meters().sidechainLufs - kLoudness (music, at (5.0), at (6.0), sr)) < 1.5);

    chain.reset();
    const auto out = aligned (runFixed (chain, padded (x, sr, 0.0), 512, &sc)[0], chain.latencySamples());
    const double before = kLoudness (out, at (2.3), at (2.85), sr), after = kLoudness (out, at (6.3), at (6.85), sr);
    CHECK (after - before > 4.5);
    CHECK (after - before < 7.5);
}

TEST_CASE ("Real-time isolation lowers noise between phrases and keeps the voice")
{
    const double sr = 48000.0;
    auto at = [sr] (double sec) { return std::int64_t (sec * sr); };
    const auto x = phrases (sr, 6.0, { { 0.5, 1.2, -14.0f }, { 2.5, 1.2, -16.0f }, { 4.3, 1.2, -14.0f } }, -45.0f);

    rt::Chain chain;
    chain.prepare (sr, 512, 1);
    auto s = neutral();
    s.restore.isolationPercent = 100.0f;
    chain.setSettings (s);
    const auto out = aligned (runFixed (chain, padded (x, sr), 512)[0], chain.latencySamples());

    CHECK (rmsDb (x, at (3.9), at (4.2)) - rmsDb (out, at (3.9), at (4.2)) > 12.0);    // gap noise
    CHECK (std::abs (rmsDb (x, at (4.6), at (5.2)) - rmsDb (out, at (4.6), at (5.2))) < 1.5);   // voice
}

TEST_CASE ("Delta listen outputs only what the clean-up removes")
{
    testsig::ReferenceTake take;
    auto at = [&] (double sec) { return std::int64_t (sec * take.sr); };
    rt::Chain chain;
    chain.prepare (take.sr, 512, 1);
    auto s = neutral();
    s.cleanup.breathGainDb = -40.0f;
    s.delta = true;
    chain.setSettings (s);
    chain.reset();   // start in delta (no crossfade from normal output)
    const auto out = aligned (runFixed (chain, padded (take.audio, take.sr), 512)[0], chain.latencySamples());

    // Vowels are not touched: nothing in the delta there. The breath is.
    CHECK (rmsDb (out, at (0.95), at (1.25)) < -80.0);
    CHECK (std::abs (rmsDb (out, at (0.45), at (0.6)) - rmsDb (take.audio, at (0.45), at (0.6))) < 1.0);
}

TEST_CASE ("Online RT60 tracker measures exponential decays")
{
    for (const float rt60 : { 0.4f, 0.8f, 1.5f })
    {
        INFO ("RT60 " << rt60);
        rt::Rt60Tracker tr;
        const double dt = 256.0 / 48000.0;
        tr.prepare (dt);
        std::mt19937 rng (5);
        std::normal_distribution<float> jitter (0.0f, 0.7f);
        // Notes at -10 dB for 0.3 s, then a free decay to the -70 dB floor.
        for (int note = 0; note < 6; ++note)
        {
            for (double tt = 0; tt < 0.3; tt += dt) tr.push (-10.0f + jitter (rng), -70.0f);
            for (double tt = 0; tt < 1.5 * rt60 + 0.2; tt += dt)
                tr.push (std::max (-70.0f, -10.0f - float (60.0 * tt / rt60)) + jitter (rng), -70.0f);
        }
        CHECK (tr.estimate() > rt60 * 0.8f);
        CHECK (tr.estimate() < rt60 * 1.2f);
    }
}

TEST_CASE ("Real-time de-reverb learns the room and shortens tails")
{
    const double sr = 48000.0;
    auto at = [sr] (double sec) { return std::int64_t (sec * sr); };

    // Six phrases, then the same through a 0.8 s room (direct-to-reverberant 0 dB).
    std::vector<float> dry (std::size_t (9.0 * sr), 0.0f);
    testsig::addFloor (dry, -80.0f);
    for (int k = 0; k < 6; ++k) testsig::addVowel (dry, sr, 0.3 + 1.4 * k, 0.5, 196.0 + 15.0 * k, -12.0f, k + 1);

    std::mt19937 rng (11);
    std::normal_distribution<float> nd (0.0f, 1.0f);
    std::vector<float> room (std::size_t (0.96 * sr), 0.0f);
    double energy = 0;
    for (std::size_t i = std::size_t (0.002 * sr); i < room.size(); ++i)
    {
        room[i] = nd (rng) * float (std::exp (-3.0 * std::log (10.0) * double (i) / sr / 0.8));
        energy += double (room[i]) * room[i];
    }
    for (auto& v : room) v *= float (1.0 / std::sqrt (energy));
    room[0] = 1.0f;

    const auto size = dsp::FFT::nextPowerOfTwo (dry.size() + room.size());
    dsp::FFT fft (size);
    std::vector<std::complex<float>> a (size), b (size);
    for (std::size_t i = 0; i < dry.size(); ++i) a[i] = dry[i];
    for (std::size_t i = 0; i < room.size(); ++i) b[i] = room[i];
    fft.forward (a.data());
    fft.forward (b.data());
    for (std::size_t i = 0; i < size; ++i) a[i] *= b[i];
    fft.inverse (a.data());
    std::vector<float> wet (dry.size());
    for (std::size_t i = 0; i < wet.size(); ++i) wet[i] = a[i].real();

    rt::Chain chain;
    chain.prepare (sr, 512, 1);
    auto s = neutral();
    s.restore.dereverbPercent = 100.0f;
    chain.setSettings (s);
    const auto out = aligned (runFixed (chain, padded (wet, sr), 512)[0], chain.latencySamples());

    // The room estimate settles on the take's decays.
    INFO ("RT60 estimate " << chain.meters().rt60);
    CHECK (std::abs (chain.meters().rt60 - 0.8f) < 0.3f);

    // Later phrases (room learned): tails 150-450 ms after each phrase end are
    // clearly lower; the phrase body keeps its level.
    for (int k = 3; k < 6; ++k)
    {
        const double end = 0.8 + 1.4 * k;
        INFO ("phrase " << k);
        CHECK (rmsDb (wet, at (end + 0.15), at (end + 0.45)) - rmsDb (out, at (end + 0.15), at (end + 0.45)) > 5.0);
        CHECK (std::abs (rmsDb (wet, at (end - 0.4), at (end - 0.1)) - rmsDb (out, at (end - 0.4), at (end - 0.1))) < 3.0);
    }
}

TEST_CASE ("Real-time chain recovers from NaN and infinite input")
{
    // A broken plug-in earlier in the chain can send NaN or Inf. The output
    // must never carry them on, and the chain must come back to normal.
    const double sr = 48000.0;
    testsig::ReferenceTake take (sr);
    vc::rt::Chain chain;
    chain.prepare (sr, 512, 2);
    vc::rt::Settings s;
    s.restore = { 50.0f, 50.0f };
    s.useSidechain = true;
    chain.setSettings (s);

    std::vector<float> l = take.audio, r = take.audio;
    for (std::size_t i = 20000; i < 20512; ++i)
    {
        l[i] = std::numeric_limits<float>::quiet_NaN();
        r[i] = (i & 1) ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
    }
    std::vector<float> sl = l, sr2 = r;
    bool allFinite = true;
    for (std::size_t pos = 0; pos + 512 <= l.size(); pos += 512)
    {
        float* p[2] { l.data() + pos, r.data() + pos };
        const float* sc[2] { sl.data() + pos, sr2.data() + pos };
        chain.process (p, 2, 512, sc, 2);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
                allFinite = allFinite && std::isfinite (p[c][i]);
    }
    CHECK (allFinite);

    // The second phrase (2.7 s on, well after the bad block) still comes out
    // at a sensible level.
    const auto lat = std::size_t (chain.latencySamples());
    double e = 0;
    for (std::size_t i = std::size_t (2.9 * sr) + lat; i < std::size_t (3.2 * sr) + lat && i < l.size(); ++i) e += double (l[i]) * l[i];
    CHECK (e > 1e-3);
    const auto m = chain.meters();
    CHECK (std::isfinite (m.outputLufs));
    CHECK (std::isfinite (m.riderGainDb));
}
