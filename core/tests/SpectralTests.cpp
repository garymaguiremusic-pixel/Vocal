#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "vocalcore/EditDocument.h"
#include "vocalcore/spectral/Spectral.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

using namespace vc;
using namespace vc::spectral;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr double kSr = 48000.0;
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

std::int64_t at (double sec) { return std::int64_t (sec * kSr); }

void addTone (std::vector<float>& x, double hz, float amp, double t0, double t1)
{
    const auto a = at (t0), b = std::min<std::int64_t> (at (t1), std::int64_t (x.size()));
    const auto ramp = at (0.005);
    for (auto i = a; i < b; ++i)
    {
        const float env = std::min ({ 1.0f, float (i - a) / float (ramp), float (b - i) / float (ramp) });
        x[std::size_t (i)] += amp * env * std::sin (kTwoPi * float (hz) * float (i) / float (kSr));
    }
}

/** Amplitude of the hz component of x[a, b) (single-bin DFT). */
double toneAmp (const std::vector<float>& x, double hz, std::int64_t a, std::int64_t b)
{
    double re = 0, im = 0;
    for (auto i = a; i < b; ++i)
    {
        const double ph = 2.0 * std::numbers::pi * hz * double (i) / kSr;
        re += x[std::size_t (i)] * std::cos (ph);
        im += x[std::size_t (i)] * std::sin (ph);
    }
    return 2.0 * std::hypot (re, im) / double (b - a);
}

double rmsDb (const std::vector<float>& x, std::int64_t a, std::int64_t b)
{
    double s = 0;
    for (auto i = a; i < b; ++i) s += double (x[std::size_t (i)]) * x[std::size_t (i)];
    return 10.0 * std::log10 (s / double (b - a) + 1e-20);
}

std::vector<TFPoint> rect (double t0, double t1, double hz0, double hz1)
{
    return { { t0 * kSr, hz0 }, { t1 * kSr, hz0 }, { t1 * kSr, hz1 }, { t0 * kSr, hz1 } };
}

SpectralEdit makeEdit (std::vector<SpectralSpan> cells, SpectralAction action, float gainDb = -30.0f)
{
    SpectralEdit e;
    e.action = action;
    e.gainDb = gainDb;
    e.fftSize = std::uint32_t (gridFor (kSr).fftSize);
    e.cells = std::move (cells);
    return e;
}

/** Sample span the edited frames can touch. */
std::pair<std::int64_t, std::int64_t> support (const SpectralEdit& e)
{
    const auto g = gridFor (kSr);
    return { std::int64_t (e.cells.front().frame) * g.hop - g.fftSize / 2,
             std::int64_t (e.cells.back().frame) * g.hop + g.fftSize / 2 };
}
} // namespace

TEST_CASE ("Spectral grid is about 43 ms at any rate")
{
    CHECK (gridFor (44100).fftSize == 2048);
    CHECK (gridFor (48000).fftSize == 2048);
    CHECK (gridFor (96000).fftSize == 4096);
    CHECK (gridFor (48000).hop == 512);
}

TEST_CASE ("Lasso polygon rasterises to the cells inside it")
{
    const auto g = gridFor (kSr);
    const auto cells = cellsFromPolygon (rect (0.5, 1.0, 1000, 2000), g, at (2.0));
    REQUIRE_FALSE (cells.empty());
    CHECK (cells.front().frame == 47);    // ceil (24000 / 512)
    CHECK (cells.back().frame == 93);     // floor (48000 / 512)
    CHECK (cells.size() == 47);
    for (const auto& c : cells)
    {
        CHECK (c.bin0 == 43);   // first bin centre >= 1000 Hz (42.67)
        CHECK (c.bin1 == 86);   // last bin centre <= 2000 Hz (85.33)
    }

    // A triangle: narrower towards its apex.
    const auto tri = cellsFromPolygon ({ { 0.5 * kSr, 500 }, { 1.0 * kSr, 500 }, { 1.0 * kSr, 4000 } }, g, at (2.0));
    REQUIRE (tri.size() > 10);
    CHECK ((tri.front().bin1 - tri.front().bin0) < (tri.back().bin1 - tri.back().bin0));
    CHECK (cellsFromPolygon ({ { 0, 100 }, { 1, 200 } }, g, at (2.0)).empty());
}

TEST_CASE ("Brush covers a disc around the stroke and joins dabs")
{
    const auto g = gridFor (kSr);
    const auto one = cellsFromBrush ({ { 1.0 * kSr, 2000 } }, 0.05 * kSr, 0.5, g, at (2.0));
    REQUIRE_FALSE (one.empty());
    const auto centreFrame = std::int32_t (std::lround (kSr / g.hop));
    CHECK (containsCell (one, centreFrame, int (g.hzToBin (2000))));
    CHECK_FALSE (containsCell (one, centreFrame, int (g.hzToBin (4000))));   // 1 octave up: outside a 0.5-octave radius
    CHECK (containsCell (one, centreFrame, int (g.hzToBin (2600))));         // ~0.38 octave up: inside

    // A long horizontal stroke covers every frame between its ends.
    const auto line = cellsFromBrush ({ { 0.2 * kSr, 3000 }, { 1.8 * kSr, 3000 } }, 0.02 * kSr, 0.2, g, at (2.0));
    for (auto f = std::int32_t (0.2 * kSr / g.hop) + 1; f < std::int32_t (1.8 * kSr / g.hop); ++f)
        REQUIRE (containsCell (line, f, int (g.hzToBin (3000))));
}

TEST_CASE ("Span set operations")
{
    std::vector<SpectralSpan> a { { 1, 10, 20 }, { 2, 10, 20 } }, b { { 1, 15, 30 }, { 3, 0, 5 } };
    const auto u = unite (a, b);
    CHECK (u == std::vector<SpectralSpan> { { 1, 10, 30 }, { 2, 10, 20 }, { 3, 0, 5 } });
    const auto d = subtract (a, std::vector<SpectralSpan> { { 1, 12, 14 }, { 2, 0, 100 } });
    CHECK (d == std::vector<SpectralSpan> { { 1, 10, 12 }, { 1, 14, 20 } });

    std::vector<SpectralEdit> edits { makeEdit (a, SpectralAction::Attenuate), makeEdit ({ { 5, 1, 2 } }, SpectralAction::Interpolate) };
    eraseCells (edits, { { 5, 0, 10 }, { 1, 0, 100 } });
    REQUIRE (edits.size() == 1);
    CHECK (edits[0].cells == std::vector<SpectralSpan> { { 2, 10, 20 } });
}

TEST_CASE ("Attenuate removes a squeak and leaves the voice and everything outside alone")
{
    std::vector<float> x (std::size_t (2.0 * kSr), 0.0f);
    addTone (x, 1000, 0.3f, 0.0, 2.0);      // "voice"
    addTone (x, 5000, 0.3f, 1.0, 1.2);      // squeak
    AudioBuffer audio (1, x.size(), kSr);
    audio.channels[0] = x;

    const auto edit = makeEdit (cellsFromPolygon (rect (0.95, 1.25, 4000, 6000), gridFor (kSr), at (2.0)), SpectralAction::Attenuate, -30.0f);
    REQUIRE (apply (audio, { edit }));
    const auto& y = audio.channels[0];

    const double before = toneAmp (x, 5000, at (1.05), at (1.15)), after = toneAmp (y, 5000, at (1.05), at (1.15));
    INFO ("squeak " << 20 * std::log10 (before) << " -> " << 20 * std::log10 (after) << " dB");
    CHECK (20 * std::log10 (after / before) < -25.0);
    CHECK_THAT (20 * std::log10 (toneAmp (y, 1000, at (1.05), at (1.15)) / toneAmp (x, 1000, at (1.05), at (1.15))), WithinAbs (0.0, 0.1));

    const auto [s0, s1] = support (edit);
    for (std::int64_t i = 0; i < std::int64_t (x.size()); ++i)
        if (i < s0 || i >= s1) REQUIRE (y[std::size_t (i)] == x[std::size_t (i)]);
}

TEST_CASE ("Attenuating part of a steady buzz fades smoothly")
{
    std::vector<float> x (std::size_t (2.0 * kSr), 0.0f);
    addTone (x, 5000, 0.3f, 0.0, 2.0);
    AudioBuffer audio (1, x.size(), kSr);
    audio.channels[0] = x;
    REQUIRE (apply (audio, { makeEdit (cellsFromPolygon (rect (0.8, 1.2, 4000, 6000), gridFor (kSr), at (2.0)), SpectralAction::Attenuate, -30.0f) }));
    const auto& y = audio.channels[0];

    CHECK (20 * std::log10 (toneAmp (y, 5000, at (0.95), at (1.05)) / 0.3) < -25.0);
    // Block-to-block level change (1 ms blocks) stays gentle: no step, no click.
    double worst = 0, prev = 20 * std::log10 (toneAmp (y, 5000, at (0.5), at (0.501)));
    for (double t = 0.501; t < 1.5; t += 0.001)
    {
        const double lvl = 20 * std::log10 (toneAmp (y, 5000, at (t), at (t + 0.001)) + 1e-9);
        worst = std::max (worst, std::abs (lvl - prev));
        prev = lvl;
    }
    INFO ("largest 1 ms level step " << worst << " dB");
    CHECK (worst < 3.0);
}

TEST_CASE ("Interpolate replaces a cough with the surrounding level and never boosts")
{
    std::mt19937 rng (5);
    std::normal_distribution<float> d (0.0f, 1.0f);
    std::vector<float> x (std::size_t (2.0 * kSr));
    for (auto& v : x) v = 0.01f * d (rng);                                       // -40 dB room/noise bed
    for (auto i = at (1.0); i < at (1.1); ++i) x[std::size_t (i)] += 0.2f * d (rng);   // cough, +26 dB
    AudioBuffer audio (1, x.size(), kSr);
    audio.channels[0] = x;

    const auto edit = makeEdit (cellsFromPolygon (rect (0.98, 1.12, 30, 24000), gridFor (kSr), at (2.0)), SpectralAction::Interpolate);
    REQUIRE (apply (audio, { edit }));
    const auto& y = audio.channels[0];

    const double bed = rmsDb (x, at (0.5), at (0.9));
    const double cough = rmsDb (y, at (1.02), at (1.08));
    INFO ("bed " << bed << " dB, cough before " << rmsDb (x, at (1.02), at (1.08)) << " after " << cough);
    CHECK_THAT (cough, WithinAbs (bed, 3.0));

    // A quiet stretch between loud ones is not raised.
    std::vector<float> z (std::size_t (2.0 * kSr), 0.0f);
    addTone (z, 800, 0.3f, 0.0, 0.9);
    addTone (z, 800, 0.3f, 1.1, 2.0);
    addTone (z, 800, 0.003f, 0.9, 1.1);
    AudioBuffer quiet (1, z.size(), kSr);
    quiet.channels[0] = z;
    REQUIRE (apply (quiet, { makeEdit (cellsFromPolygon (rect (0.95, 1.05, 300, 3000), gridFor (kSr), at (2.0)), SpectralAction::Interpolate) }));
    CHECK (rmsDb (quiet.channels[0], at (0.97), at (1.03)) <= rmsDb (z, at (0.97), at (1.03)) + 0.1);
}

TEST_CASE ("Spectral edits for another rate's grid are ignored; every channel is processed")
{
    std::vector<float> x (std::size_t (kSr), 0.0f);
    addTone (x, 5000, 0.3f, 0.0, 1.0);
    AudioBuffer audio (2, x.size(), kSr);
    audio.channels[0] = x;
    audio.channels[1] = x;

    auto other = makeEdit (cellsFromPolygon (rect (0.2, 0.8, 4000, 6000), gridFor (kSr), at (1.0)), SpectralAction::Attenuate);
    other.fftSize = 4096;
    auto copy = audio;
    REQUIRE (apply (copy, { other }));
    CHECK (copy.channels == audio.channels);

    other.fftSize = 2048;
    REQUIRE (apply (copy, { other }));
    CHECK (copy.channels[0] != x);
    CHECK (copy.channels[0] == copy.channels[1]);
    CHECK_FALSE (apply (audio, { other }, [] { return true; }));
}

TEST_CASE ("Display spectrogram levels and axis")
{
    std::vector<float> x (std::size_t (kSr), 0.0f);
    addTone (x, 1000, 0.5f, 0.0, 1.0);
    AudioBuffer audio (1, x.size(), kSr);
    audio.channels[0] = x;
    const auto s = computeSpectrogram (audio, 256);
    REQUIRE (s.numFrames == gridFor (kSr).numFrames (std::int64_t (x.size())));
    CHECK_THAT (s.rowToHz (s.hzToRow (1234.0)), WithinAbs (1234.0, 1e-6));

    const auto f = s.numFrames / 2;
    int best = 0;
    for (int r = 0; r < s.rows; ++r) if (s.at (f, r) > s.at (f, best)) best = r;
    CHECK (std::abs (best - int (s.hzToRow (1000))) <= 1);
    const double db = s.at (f, best) / 255.0 * 100.0 - 100.0;
    CHECK_THAT (db, WithinAbs (-6.0, 1.5));
    CHECK (s.at (f, int (s.hzToRow (8000))) < 60);   // far from the tone: low
}

TEST_CASE ("Spectral edits round-trip through the edit document")
{
    EditDocument doc;
    doc.spectralEdits.push_back (makeEdit ({ { 3, 10, 40 }, { 4, 12, 44 } }, SpectralAction::Interpolate, -12.0f));
    doc.spectralEdits.push_back (makeEdit ({ { 100, 0, 1025 } }, SpectralAction::Attenuate, -48.0f));
    const auto back = EditDocument::deserialize (doc.serialize());
    REQUIRE (back.has_value());
    CHECK (*back == doc);
}
