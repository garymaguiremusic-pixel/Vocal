#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "TestSignals.h"
#include "vocalcore/EditDocument.h"
#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/dsp/FFT.h"
#include "vocalcore/restore/Restoration.h"

#include <cmath>
#include <complex>
#include <random>

using namespace vc;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double kSr = 48000.0;
std::int64_t at (double s) { return std::int64_t (s * kSr); }

/** Three sung phrases with long gaps (room for reverb tails), floor -80 dB. */
std::vector<float> dryTake()
{
    std::vector<float> x (std::size_t (4.0 * kSr), 0.0f);
    testsig::addFloor (x, -80.0f);
    testsig::addVowel (x, kSr, 0.30, 0.50, 220, -12.0f, 1);
    testsig::addVowel (x, kSr, 1.60, 0.50, 196, -12.0f, 2);
    testsig::addVowel (x, kSr, 2.90, 0.50, 247, -12.0f, 3);
    return x;
}

/** Exponentially decaying noise impulse response, direct-to-reverberant 0 dB. */
std::vector<float> roomResponse (double rt60, std::uint32_t seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> d (0.0f, 1.0f);
    std::vector<float> h (std::size_t (std::min (2.0, 1.2 * rt60) * kSr), 0.0f);
    double energy = 0;
    for (std::size_t i = std::size_t (0.002 * kSr); i < h.size(); ++i)
    {
        h[i] = d (rng) * float (std::exp (-3.0 * std::log (10.0) * double (i) / kSr / rt60));
        energy += double (h[i]) * h[i];
    }
    const float g = float (1.0 / std::sqrt (energy));
    for (auto& v : h) v *= g;
    h[0] = 1.0f;
    return h;
}

std::vector<float> convolve (const std::vector<float>& x, const std::vector<float>& h)
{
    const auto size = dsp::FFT::nextPowerOfTwo (x.size() + h.size());
    dsp::FFT fft (size);
    std::vector<std::complex<float>> a (size), b (size);
    for (std::size_t i = 0; i < x.size(); ++i) a[i] = x[i];
    for (std::size_t i = 0; i < h.size(); ++i) b[i] = h[i];
    fft.forward (a.data());
    fft.forward (b.data());
    for (std::size_t i = 0; i < size; ++i) a[i] *= b[i];
    fft.inverse (a.data());
    std::vector<float> y (x.size());
    for (std::size_t i = 0; i < y.size(); ++i) y[i] = a[i].real();
    return y;
}

double energyDb (const std::vector<float>& x, std::int64_t a, std::int64_t b)
{
    double s = 0;
    for (auto i = a; i < b; ++i) s += double (x[std::size_t (i)]) * x[std::size_t (i)];
    return 10.0 * std::log10 (s / double (b - a) + 1e-20);
}

/** 10 log10 (|ref|^2 / |y - ref|^2) over [a, b). */
double snrDb (const std::vector<float>& ref, const std::vector<float>& y, std::int64_t a, std::int64_t b)
{
    double s = 0, e = 0;
    for (auto i = a; i < b; ++i)
    {
        s += double (ref[std::size_t (i)]) * ref[std::size_t (i)];
        const double d = double (y[std::size_t (i)]) - ref[std::size_t (i)];
        e += d * d;
    }
    return 10.0 * std::log10 (s / (e + 1e-20));
}

std::vector<float> process (const std::vector<float>& x, RestoreSettings s)
{
    AudioBuffer audio (1, x.size(), kSr);
    audio.channels[0] = x;
    const auto analysis = analysis::analyze (x, kSr);
    REQUIRE (restore::apply (audio, analysis, s));
    return audio.channels[0];
}

struct ConstantMask final : restore::MaskEstimator
{
    float value;
    explicit ConstantMask (float v) : value (v) {}
    void prepare (const restore::Grid&, const AnalysisResult&, std::span<const float>) override {}
    void process (const restore::FrameContext&, std::span<float> gain) override { std::fill (gain.begin(), gain.end(), value); }
};
} // namespace

TEST_CASE ("Restoration grid is ~21 ms at 75 % overlap")
{
    CHECK (restore::gridFor (48000).fftSize == 1024);
    CHECK (restore::gridFor (44100).fftSize == 1024);
    CHECK (restore::gridFor (96000).fftSize == 2048);
    CHECK (restore::gridFor (48000).hop == 256);
}

TEST_CASE ("Blind RT60 estimate follows the room")
{
    const auto dry = dryTake();
    for (double rt : { 0.4, 0.8, 1.2 })
    {
        const auto wet = convolve (dry, roomResponse (rt, 7));
        const auto est = restore::estimateRt60 (analysis::analyze (wet, kSr));
        REQUIRE (est.has_value());
        INFO ("RT60 " << rt << " estimated " << *est);
        CHECK (std::abs (*est - rt) < 0.3 * rt);
    }
    // A dry take only has fast decays.
    const auto dryEst = restore::estimateRt60 (analysis::analyze (dry, kSr));
    CHECK ((! dryEst.has_value() || *dryEst < 0.2f));
}

TEST_CASE ("De-reverb moves the take closer to the dry signal and shortens tails")
{
    const auto dry = dryTake();
    const auto room = roomResponse (0.8, 11);
    const auto wet = convolve (dry, room);
    const auto out = process (wet, { 100.0f, 0.0f });

    // De-reverb targets the late reverb (after ~50 ms); early reflections are
    // part of the voice's sound and stay. So the reference is the dry take
    // through the first 50 ms of the room.
    auto early = room;
    early.resize (std::size_t (0.05 * kSr));
    const auto target = convolve (dry, early);
    const double before = snrDb (target, wet, at (0.25), at (3.9)), after = snrDb (target, out, at (0.25), at (3.9));
    INFO ("target-to-error ratio " << before << " -> " << after << " dB");
    // Magnitude-domain suppression can't restore the waveform under a steady
    // note (the reverb shares its bins, with scrambled phase), so this only
    // checks it moves the right way; the tail and decay checks below carry the test.
    CHECK (after > before + 0.5);

    // The room measures smaller afterwards.
    const auto rtIn = restore::estimateRt60 (analysis::analyze (wet, kSr));
    const auto rtOut = restore::estimateRt60 (analysis::analyze (out, kSr));
    REQUIRE (rtIn.has_value());
    INFO ("RT60 estimate " << *rtIn << " -> " << (rtOut ? *rtOut : 0.0f));
    CHECK ((! rtOut.has_value() || *rtOut < 0.7f * *rtIn));

    // Tails after each phrase (0.15-0.6 s after the end) drop markedly...
    for (double end : { 0.80, 2.10, 3.40 })
    {
        const double tailIn = energyDb (wet, at (end + 0.15), at (end + 0.6));
        const double tailOut = energyDb (out, at (end + 0.15), at (end + 0.6));
        INFO ("tail after " << end << ": " << tailIn << " -> " << tailOut);
        CHECK (tailOut < tailIn - 6.0);
    }
    // ...while the sung part keeps most of its level.
    CHECK (energyDb (out, at (0.4), at (0.75)) > energyDb (wet, at (0.4), at (0.75)) - 3.0);
}

TEST_CASE ("Isolation removes steady noise and bleed between phrases, keeps the voice")
{
    const auto dry = dryTake();
    auto noisy = dry;
    std::mt19937 rng (3);
    std::normal_distribution<float> d (0.0f, 1.0f);
    std::vector<float> noise (dry.size());
    for (auto& v : noise) v = 0.004f * d (rng);   // about -48 dBFS
    for (std::size_t i = 0; i < noisy.size(); ++i) noisy[i] += noise[i];

    const auto out = process (noisy, { 0.0f, 100.0f });
    const double gapIn = energyDb (noisy, at (1.0), at (1.4)), gapOut = energyDb (out, at (1.0), at (1.4));
    INFO ("gap noise " << gapIn << " -> " << gapOut);
    CHECK (gapOut < gapIn - 20.0);

    const double before = snrDb (dry, noisy, at (0.25), at (3.6)), after = snrDb (dry, out, at (0.25), at (3.6));
    INFO ("SNR " << before << " -> " << after);
    CHECK (after > before + 6.0);
    CHECK_THAT (energyDb (out, at (0.4), at (0.75)), WithinAbs (energyDb (dry, at (0.4), at (0.75)), 1.5));

    // The gating does not create clicks.
    const auto again = analysis::analyze (out, kSr);
    for (const auto& e : again.events)
        CHECK_FALSE ((e.type == EventType::Click && e.strength >= 6.0f));
}

TEST_CASE ("Restoration off is bit-identical; the STFT path reconstructs exactly enough")
{
    const auto dry = dryTake();
    CHECK (process (dry, {}) == dry);

    AudioBuffer audio (2, dry.size(), kSr);
    audio.channels[0] = dry;
    audio.channels[1] = dry;
    const auto analysis = analysis::analyze (dry, kSr);

    ConstantMask unity (1.0f);
    auto copy = audio;
    REQUIRE (restore::apply (copy, analysis, {}, {}, &unity));
    double worst = 0;
    for (std::size_t i = 0; i < dry.size(); ++i) worst = std::max (worst, double (std::abs (copy.channels[0][i] - dry[i])));
    CHECK (worst < 1e-5);

    ConstantMask half (0.5f);
    copy = audio;
    REQUIRE (restore::apply (copy, analysis, {}, {}, &half));
    for (std::size_t i = 0; i < dry.size(); i += 97)
        REQUIRE_THAT (copy.channels[0][i], WithinAbs (0.5f * dry[i], 1e-5));
    CHECK (copy.channels[0] == copy.channels[1]);

    CHECK_FALSE (restore::apply (copy, analysis, { 50.0f, 50.0f }, [] { return true; }));
}

TEST_CASE ("Restore settings round-trip through the edit document")
{
    EditDocument doc;
    doc.restore = { 35.0f, 70.0f };
    const auto back = EditDocument::deserialize (doc.serialize());
    REQUIRE (back.has_value());
    CHECK (back->restore == doc.restore);
}
