#pragma once

// Deterministic synthetic vocal material with known event positions.
#include "vocalcore/dsp/Biquad.h"

#include <cmath>
#include <algorithm>
#include <cstdint>
#include <numbers>
#include <random>
#include <vector>

namespace testsig
{
inline float dbToAmp (float db) { return std::pow (10.0f, db / 20.0f); }

/** Harmonic "vowel": f0 with 30 harmonics shaped by three formants, light
    vibrato and 15 ms attack/release ramps. Peak level ~ levelDb dBFS. */
inline void addVowel (std::vector<float>& out, double sr, double startSec, double durSec,
                      double f0, float levelDb, std::uint32_t seed = 1)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> ph (0, 2 * std::numbers::pi);
    const double formants[3] = { 700, 1200, 2600 }, bw[3] = { 110, 130, 200 };
    std::vector<double> amps, phases;
    for (int k = 1; k <= 30; ++k)
    {
        const double fk = f0 * k;
        double a = 0;
        for (int j = 0; j < 3; ++j)
            a += 1.0 / (1.0 + std::pow ((fk - formants[j]) / bw[j], 2.0));
        amps.push_back ((a + 0.02) / std::sqrt (double (k)));
        phases.push_back (ph (rng));
    }
    double norm = 0; for (double a : amps) norm += a;

    const auto s0 = std::size_t (startSec * sr), n = std::size_t (durSec * sr);
    const auto ramp = std::size_t (0.015 * sr);
    const double amp = dbToAmp (levelDb) / norm;
    double phase = 0;
    for (std::size_t i = 0; i < n && s0 + i < out.size(); ++i)
    {
        const double t = double (i) / sr;
        const double f = f0 * (1.0 + 0.01 * std::sin (2 * std::numbers::pi * 5.5 * t));
        phase += 2 * std::numbers::pi * f / sr;
        double s = 0;
        for (std::size_t k = 0; k < amps.size(); ++k)
            if (f0 * double (k + 1) < sr * 0.45)
                s += amps[k] * std::sin (double (k + 1) * phase + phases[k]);
        const double env = std::min ({ 1.0, double (i) / double (ramp), double (n - i) / double (ramp) });
        out[s0 + i] += float (amp * env * s);
    }
}

/** Band-limited noise burst (breaths, sibilants) with raised-cosine envelope. */
inline void addNoise (std::vector<float>& out, double sr, double startSec, double durSec,
                      double lowHz, double highHz, float rmsDb, std::uint32_t seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> d (0, 1);
    vc::dsp::Biquad hp1 (vc::dsp::BiquadCoeffs::highPass (sr, lowHz)), hp2 (vc::dsp::BiquadCoeffs::highPass (sr, lowHz));
    vc::dsp::Biquad lp1 (vc::dsp::BiquadCoeffs::lowPass (sr, highHz)), lp2 (vc::dsp::BiquadCoeffs::lowPass (sr, highHz));
    const auto s0 = std::size_t (startSec * sr), n = std::size_t (durSec * sr);
    std::vector<float> tmp (n);
    double ms = 0;
    for (std::size_t i = 0; i < n; ++i)
    {
        tmp[i] = lp2.process (lp1.process (hp2.process (hp1.process (d (rng)))));
        ms += double (tmp[i]) * tmp[i];
    }
    const float g = dbToAmp (rmsDb) / float (std::sqrt (ms / double (n)) + 1e-12);
    for (std::size_t i = 0; i < n && s0 + i < out.size(); ++i)
    {
        const double env = 0.5 - 0.5 * std::cos (2 * std::numbers::pi * double (i) / double (n));
        out[s0 + i] += float (env) * g * tmp[i] * 1.22f;
    }
}

/** Plosive pop: a decaying 45 Hz thump plus a little LF noise, ~60 ms. */
inline void addPlosive (std::vector<float>& out, double sr, double startSec, float peakDb)
{
    const auto s0 = std::size_t (startSec * sr), n = std::size_t (0.06 * sr);
    const float a = dbToAmp (peakDb);
    for (std::size_t i = 0; i < n && s0 + i < out.size(); ++i)
    {
        const double t = double (i) / sr;
        const double env = (1.0 - std::exp (-t / 0.002)) * std::exp (-t / 0.018);
        out[s0 + i] += float (a * env * std::sin (2 * std::numbers::pi * 45.0 * t));
    }
}

/** Mouth click: a 3-sample bipolar spike. */
inline void addClick (std::vector<float>& out, double sr, double atSec, float amp)
{
    const auto i = std::size_t (atSec * sr);
    if (i + 2 < out.size()) { out[i] += amp; out[i + 1] -= amp * 0.8f; out[i + 2] += amp * 0.3f; }
}

inline void addFloor (std::vector<float>& out, float rmsDb, std::uint32_t seed = 99)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> d (0, dbToAmp (rmsDb));
    for (auto& s : out) s += d (rng);
}

/** The reference take used by the analysis tests (all times in seconds):
    0.30-0.70 breath | 0.80 plosive into vowel 0.82-1.30 | sibilant 1.30-1.45 |
    vowel 1.45-2.00 with click at 1.70 | gap | 2.70-3.40 quieter vowel (-10 dB) |
    sibilant 3.40-3.55 | click between phrases at 4.20 | end 4.6 */
struct ReferenceTake
{
    double sr;
    std::vector<float> audio;

    explicit ReferenceTake (double sampleRate = 48000.0) : sr (sampleRate), audio (std::size_t (4.6 * sampleRate), 0.0f)
    {
        addFloor (audio, -66.0f);
        addNoise (audio, sr, 0.30, 0.40, 300, 3500, -38.0f, 11);           // breath
        addPlosive (audio, sr, 0.80, -8.0f);                               // "p"
        addVowel (audio, sr, 0.82, 0.48, 220, -12.0f, 1);
        addNoise (audio, sr, 1.30, 0.15, 5000, 11000, -22.0f, 12);         // "s"
        addVowel (audio, sr, 1.45, 0.55, 196, -12.0f, 2);
        addClick (audio, sr, 1.70, 0.25f);                                 // click in a word
        addVowel (audio, sr, 2.70, 0.70, 247, -22.0f, 3);                  // quieter phrase
        addNoise (audio, sr, 3.40, 0.15, 5000, 11000, -30.0f, 13);         // "s"
        addClick (audio, sr, 4.20, 0.05f);                                 // click in a gap
    }
};
} // namespace testsig
