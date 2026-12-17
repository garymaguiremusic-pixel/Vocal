#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "vocalcore/dsp/Biquad.h"
#include "vocalcore/dsp/FFT.h"
#include "vocalcore/dsp/KWeighting.h"
#include "vocalcore/dsp/LPC.h"

#include <cmath>
#include <numbers>
#include <random>

using namespace vc::dsp;
using Catch::Matchers::WithinAbs;

TEST_CASE ("FFT matches a naive DFT and inverts")
{
    constexpr std::size_t n = 64;
    FFT fft (n);
    std::vector<std::complex<float>> x (n), ref (n);
    std::mt19937 rng (1);
    std::uniform_real_distribution<float> d (-1, 1);
    for (auto& v : x) v = { d (rng), d (rng) };

    for (std::size_t k = 0; k < n; ++k)
    {
        std::complex<double> s;
        for (std::size_t t = 0; t < n; ++t)
            s += std::complex<double> (x[t]) * std::polar (1.0, -2.0 * std::numbers::pi * double (k * t) / double (n));
        ref[k] = std::complex<float> (s);
    }

    auto y = x;
    fft.forward (y.data());
    for (std::size_t k = 0; k < n; ++k)
        CHECK (std::abs (y[k] - ref[k]) < 1e-3f);

    fft.inverse (y.data());
    for (std::size_t k = 0; k < n; ++k)
        CHECK (std::abs (y[k] - x[k]) < 1e-5f);
}

TEST_CASE ("K-weighting at 48 kHz matches the BS.1770 coefficient table")
{
    const auto s = KWeighting::shelfCoeffs (48000.0);
    CHECK_THAT (s.b0, WithinAbs (1.53512485958697, 1e-6));
    CHECK_THAT (s.b1, WithinAbs (-2.69169618940638, 1e-6));
    CHECK_THAT (s.b2, WithinAbs (1.19839281085285, 1e-6));
    CHECK_THAT (s.a1, WithinAbs (-1.69065929318241, 1e-6));
    CHECK_THAT (s.a2, WithinAbs (0.73248077421585, 1e-6));

    const auto h = KWeighting::highPassCoeffs (48000.0);
    CHECK_THAT (h.a1, WithinAbs (-1.99004745483398, 1e-6));
    CHECK_THAT (h.a2, WithinAbs (0.99007225036621, 1e-6));
}

TEST_CASE ("A -20 dBFS 997 Hz sine measures -23.0 LUFS (mono), at 44.1 and 48 kHz")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        KWeighting k (sr);
        const auto amp = std::pow (10.0, -20.0 / 20.0);
        double sum = 0;
        const int n = int (sr * 2), skip = int (sr * 0.5);
        for (int i = 0; i < n; ++i)
        {
            const float y = k.process (float (amp * std::sin (2 * std::numbers::pi * 997.0 * i / sr)));
            if (i >= skip) sum += double (y) * y;
        }
        CHECK_THAT (meanSquareToLufs (sum / (n - skip)), WithinAbs (-23.01, 0.05));
    }
}

TEST_CASE ("Biquad high-pass attenuates below cutoff")
{
    const auto c = BiquadCoeffs::highPass (48000, 150);
    CHECK (c.magnitudeAt (48000, 30) < 0.1);
    CHECK_THAT (c.magnitudeAt (48000, 5000), WithinAbs (1.0, 0.01));
}

TEST_CASE ("LPC whitens an autoregressive process")
{
    // x[n] = 1.6 x[n-1] - 0.8 x[n-2] + e[n]
    std::mt19937 rng (7);
    std::normal_distribution<float> e (0, 0.1f);
    std::vector<float> x (8000, 0.0f);
    for (std::size_t i = 2; i < x.size(); ++i)
        x[i] = 1.6f * x[i - 1] - 0.8f * x[i - 2] + e (rng);

    const auto a = lpcCoefficients (x.data(), x.size(), 2);
    CHECK_THAT (a[1], WithinAbs (-1.6, 0.05));
    CHECK_THAT (a[2], WithinAbs (0.8, 0.05));

    std::vector<float> r (x.size());
    lpcResidual (x.data(), x.size(), a, r.data());
    double ex = 0, er = 0;
    for (std::size_t i = 100; i < x.size(); ++i) { ex += x[i] * x[i]; er += r[i] * r[i]; }
    CHECK (er < ex * 0.2);
}
