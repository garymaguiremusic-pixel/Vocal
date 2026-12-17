#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/dsp/FFT.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace vc::analysis
{
namespace
{
    float toDb (double meanSquare) { return meanSquare > 1e-14 ? float (10.0 * std::log10 (meanSquare)) : -140.0f; }
}

FrameTrack computeFrames (std::span<const float> x, double sr, const Hooks& hooks)
{
    FrameTrack t;
    t.hopSamples = std::max (1, int (std::lround (sr * 0.005)));                  // 5 ms
    const std::size_t win = dsp::FFT::nextPowerOfTwo (std::size_t (sr * 0.02));  // ~21 ms spectral frame
    const std::size_t pwin = dsp::FFT::nextPowerOfTwo (std::size_t (sr * 0.04)); // ~43 ms pitch frame
    const std::size_t pfft = pwin * 2;                                           // zero-padded: linear autocorrelation

    const std::size_t numHops = x.empty() ? 0 : (x.size() + std::size_t (t.hopSamples) - 1) / std::size_t (t.hopSamples);
    t.rmsDb.resize (numHops);
    t.lfRatio.resize (numHops);
    t.hfRatio.resize (numHops);
    t.flatness.resize (numHops);
    t.periodicity.resize (numHops);
    t.kMeanSquare.resize (numHops, 0.0f);   // filled by computeLoudness

    dsp::FFT fft (win), pitchFft (pfft);
    std::vector<float> hann (win), phann (pwin), frame (win), pframe (pwin), power (win / 2 + 1);
    std::vector<std::complex<float>> scratch (win), pscratch (pfft);
    for (std::size_t i = 0; i < win; ++i)  hann[i]  = float (0.5 - 0.5 * std::cos (2 * std::numbers::pi * double (i) / double (win)));
    for (std::size_t i = 0; i < pwin; ++i) phann[i] = float (0.5 - 0.5 * std::cos (2 * std::numbers::pi * double (i) / double (pwin)));
    double hannSum = 0; for (float w : hann) hannSum += w * w;

    // Autocorrelation of the pitch window, for Boersma's normalisation.
    std::vector<float> windowAc (pwin, 0.0f);
    {
        for (std::size_t i = 0; i < pfft; ++i) pscratch[i] = { i < pwin ? phann[i] : 0.0f, 0.0f };
        pitchFft.forward (pscratch.data());
        for (auto& c : pscratch) c = { std::norm (c), 0.0f };
        pitchFft.inverse (pscratch.data());
        for (std::size_t i = 0; i < pwin; ++i) windowAc[i] = pscratch[i].real() / std::max (1e-12f, pscratch[0].real());
    }

    const double binHz = sr / double (win);
    const auto bin = [&] (double hz) { return std::min (win / 2, std::size_t (hz / binHz)); };
    const std::size_t lfEnd = std::max<std::size_t> (1, bin (120.0));
    const std::size_t hfStart = bin (4500.0), hfEnd = bin (std::min (16000.0, sr * 0.49));
    const std::size_t flatStart = bin (300.0), flatEnd = bin (std::min (8000.0, sr * 0.49));
    const std::size_t totStart = bin (30.0);
    const auto minLag = std::size_t (sr / 500.0), maxLag = std::min (pwin - 1, std::size_t (sr / 70.0));

    for (std::size_t h = 0; h < numHops; ++h)
    {
        if ((h & 255) == 0)
        {
            if (hooks.cancelled()) return {};
            hooks.report (float (h) / float (numHops));
        }

        const auto centre = std::int64_t (h) * t.hopSamples;

        // --- spectral frame ---
        double ms = 0;
        for (std::size_t i = 0; i < win; ++i)
        {
            const auto idx = centre - std::int64_t (win / 2) + std::int64_t (i);
            const float s = (idx >= 0 && idx < std::int64_t (x.size())) ? x[std::size_t (idx)] : 0.0f;
            frame[i] = s * hann[i];
            ms += double (frame[i]) * frame[i];
        }
        t.rmsDb[h] = toDb (ms / hannSum);
        fft.powerSpectrum (frame.data(), win, scratch.data(), power.data());

        double total = 1e-20, lf = 0, hf = 0, logSum = 0, linSum = 0;
        for (std::size_t k = totStart; k <= hfEnd; ++k) total += power[k];
        for (std::size_t k = 1; k < lfEnd; ++k) lf += power[k];
        for (std::size_t k = hfStart; k <= hfEnd; ++k) hf += power[k];
        for (std::size_t k = flatStart; k < flatEnd; ++k)
        {
            logSum += std::log (double (power[k]) + 1e-20);
            linSum += double (power[k]) + 1e-20;
        }
        const double nFlat = double (flatEnd - flatStart);
        t.lfRatio[h] = float (lf / (total + lf));
        t.hfRatio[h] = float (hf / total);
        t.flatness[h] = nFlat > 0 ? float (std::exp (logSum / nFlat) / (linSum / nFlat)) : 0.0f;

        // --- periodicity (normalised autocorrelation, Boersma 1993) ---
        for (std::size_t i = 0; i < pwin; ++i)
        {
            const auto idx = centre - std::int64_t (pwin / 2) + std::int64_t (i);
            pframe[i] = ((idx >= 0 && idx < std::int64_t (x.size())) ? x[std::size_t (idx)] : 0.0f) * phann[i];
        }
        for (std::size_t i = 0; i < pfft; ++i) pscratch[i] = { i < pwin ? pframe[i] : 0.0f, 0.0f };
        pitchFft.forward (pscratch.data());
        for (auto& c : pscratch) c = { std::norm (c), 0.0f };
        pitchFft.inverse (pscratch.data());

        const float r0 = pscratch[0].real();
        float best = 0.0f;
        if (r0 > 1e-10f)
            for (std::size_t lag = minLag; lag <= maxLag; ++lag)
                if (windowAc[lag] > 0.05f)
                    best = std::max (best, (pscratch[lag].real() / r0) / windowAc[lag]);
        t.periodicity[h] = std::clamp (best, 0.0f, 1.0f);
    }
    hooks.report (1.0f);
    return t;
}
} // namespace vc::analysis
