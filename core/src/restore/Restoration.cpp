#include "vocalcore/restore/Restoration.h"
#include "vocalcore/dsp/FFT.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

namespace vc::restore
{
namespace
{
    constexpr double kPi = std::numbers::pi;

    std::vector<float> sqrtHann (int n)
    {
        std::vector<float> w (static_cast<std::size_t> (n));
        for (int i = 0; i < n; ++i)
            w[std::size_t (i)] = float (std::sqrt (0.5 - 0.5 * std::cos (2.0 * kPi * i / n)));
        return w;
    }

    /** Windowed frame f of x (centre f * hop), forward transformed into buf. */
    void frameSpectrum (std::span<const float> x, std::int64_t f, const Grid& g, const std::vector<float>& win,
                        const dsp::FFT& fft, std::complex<float>* buf)
    {
        const auto n = std::int64_t (x.size());
        const auto start = f * g.hop - g.fftSize / 2;
        for (int i = 0; i < g.fftSize; ++i)
        {
            const auto t = start + i;
            buf[i] = { (t >= 0 && t < n) ? x[std::size_t (t)] * win[std::size_t (i)] : 0.0f, 0.0f };
        }
        fft.forward (buf);
    }

    /** Voice activity per STFT frame from the analysis' activity regions,
        widened by 40 ms before and 60 ms after each region: offline we can
        open ahead of an onset and keep soft endings. */
    std::vector<char> activityPerFrame (const AnalysisResult& a, const Grid& g, std::int64_t numFrames)
    {
        const auto pre = std::int64_t (0.04 * g.sampleRate), post = std::int64_t (0.06 * g.sampleRate);
        std::vector<char> active (std::size_t (numFrames), 0);
        std::size_t r = 0;
        for (std::int64_t f = 0; f < numFrames; ++f)
        {
            const auto c = f * g.hop;
            while (r < a.activity.size() && a.activity[r].end + post <= c) ++r;
            active[std::size_t (f)] = r < a.activity.size() && a.activity[r].start - pre <= c;
        }
        return active;
    }

    //==========================================================================
    class DspEstimator final : public MaskEstimator
    {
    public:
        explicit DspEstimator (const RestoreSettings& s)
            : dereverb (std::clamp (s.dereverbPercent, 0.0f, 100.0f) / 100.0f),
              isolation (std::clamp (s.isolationPercent, 0.0f, 100.0f) / 100.0f) {}

        void prepare (const Grid& grid, const AnalysisResult& analysis, std::span<const float> mono) override
        {
            g = grid;
            const auto bins = std::size_t (g.numBins());
            const double frameSec = g.hop / g.sampleRate;

            // Late reverberation (Habets): a recursive estimate of the
            // reverberant PSD decays by the room per frame and is fed by the
            // observed PSD with weight kappa, set for a direct-to-reverberant
            // ratio of about 0 dB (it can't be measured blind). The late part
            // is that estimate Td = 50 ms ago, decayed over the rest of Td.
            rt60 = estimateRt60 (analysis).value_or (0.5f);
            const double delta = 3.0 * std::log (10.0) / rt60;
            frameDecay = float (std::exp (-2.0 * delta * frameSec));
            kappa = (1.0f - frameDecay) / frameDecay;
            delayFrames = std::max (2, int (std::lround (0.05 / frameSec)));
            lateFactor = float (std::exp (-2.0 * delta * (delayFrames - 1) * frameSec));
            alphaX = float (std::exp (-frameSec / 0.02));
            history.assign (std::size_t (delayFrames - 1), std::vector<float> (bins, 0.0f));
            lambdaX.assign (bins, 0.0f);
            lambdaR.assign (bins, 0.0f);

            // Noise: initialise from the frames outside voice activity.
            const auto numFrames = std::int64_t (mono.size()) / g.hop + 1;
            const auto active = activityPerFrame (analysis, g, numFrames);
            const dsp::FFT fft (static_cast<std::size_t> (g.fftSize));
            const auto win = sqrtHann (g.fftSize);
            std::vector<std::complex<float>> buf (static_cast<std::size_t> (g.fftSize));
            std::vector<double> sum (bins, 0.0);
            int count = 0;
            for (std::int64_t f = 0; f < numFrames; ++f)
            {
                if (active[std::size_t (f)]) continue;
                frameSpectrum (mono, f, g, win, fft, buf.data());
                for (std::size_t b = 0; b < bins; ++b) sum[b] += std::norm (buf[b]);
                ++count;
            }
            lambdaN.assign (bins, 0.0f);
            haveNoise = count >= 10;
            if (haveNoise)
                for (std::size_t b = 0; b < bins; ++b) lambdaN[b] = float (sum[b] / count);

            // Minimum statistics over ~1.5 s in 8 sub-windows.
            subLen = std::max (1, int (1.5 / frameSec / kSubWindows));
            subCount = 0;
            pSmooth.assign (bins, 0.0f);
            curMin.assign (bins, 1e30f);
            subMins.assign (kSubWindows, std::vector<float> (bins, 1e30f));

            prevPower.assign (bins, 0.0f);
            prevGain.assign (bins, 1.0f);
            prevOut.assign (bins, 1.0f);
            raw.assign (bins, 1.0f);
            gapGain = 1.0f;
            alphaGap = float (std::exp (-frameSec / 0.03));
            frameIndex = 0;
        }

        void process (const FrameContext& ctx, std::span<float> gain) override
        {
            const auto bins = lambdaX.size();
            const auto P = ctx.power;

            // --- De-reverb (spectral subtraction of the late-reverb PSD) ---
            auto& oldest = history[std::size_t (frameIndex % (delayFrames - 1))];   // lambdaR from Td - 1 frame ago
            for (std::size_t b = 0; b < bins; ++b)
            {
                lambdaX[b] = frameIndex == 0 ? P[b] : alphaX * lambdaX[b] + (1.0f - alphaX) * P[b];
                float gr = 1.0f;
                if (dereverb > 0.0f && frameIndex >= delayFrames)
                {
                    const float late = lateFactor * oldest[b];
                    // Power subtraction |S|^2 = |X|^2 - mu * late, as an amplitude gain.
                    const float mu = 1.0f + dereverb;
                    const float ratio = mu * late / std::max (lambdaX[b], 1e-20f);
                    gr = std::sqrt (std::max (0.0f, 1.0f - ratio));
                    gr = std::max (gr, std::pow (10.0f, -24.0f * dereverb / 20.0f));
                }
                raw[b] = gr;

                // Update the recursions with this frame (used from the next frame on).
                lambdaR[b] = frameDecay * ((1.0f - kappa) * lambdaR[b] + kappa * lambdaX[b]);
                oldest[b] = lambdaR[b];
            }

            // --- Isolation: noise PSD, decision-directed Wiener gain ---
            if (isolation > 0.0f)
            {
                for (std::size_t b = 0; b < bins; ++b)
                {
                    pSmooth[b] = frameIndex == 0 ? P[b] : 0.85f * pSmooth[b] + 0.15f * P[b];
                    curMin[b] = std::min (curMin[b], pSmooth[b]);
                }
                if (++subCount >= subLen)
                {
                    subMins[std::size_t (subIndex)] = curMin;
                    subIndex = (subIndex + 1) % kSubWindows;
                    std::fill (curMin.begin(), curMin.end(), 1e30f);
                    subCount = 0;
                }

                const float floorGain = std::pow (10.0f, -24.0f * isolation / 20.0f);
                for (std::size_t b = 0; b < bins; ++b)
                {
                    float minStat = curMin[b];
                    for (const auto& m : subMins) minStat = std::min (minStat, m[b]);
                    minStat *= 1.5f;   // bias of the minimum

                    if (! ctx.voiceActive)
                        lambdaN[b] = haveNoise || frameIndex > 0 ? 0.9f * lambdaN[b] + 0.1f * P[b] : P[b];
                    else if (! haveNoise && minStat < 1e29f)
                        lambdaN[b] = minStat;
                    const float ln = std::max (lambdaN[b], 1e-20f);

                    const float gamma = P[b] / ln;
                    const float xi = 0.96f * prevGain[b] * prevGain[b] * prevPower[b] / ln + 0.04f * std::max (gamma - 1.0f, 0.0f);
                    const float gn = xi / (1.0f + xi);
                    prevGain[b] = gn;
                    prevPower[b] = P[b];
                    raw[b] *= std::max (gn, floorGain);
                }

                // Bleed and noise between phrases: extra broadband reduction, smoothed.
                const float target = ctx.voiceActive ? 1.0f : std::pow (10.0f, -12.0f * isolation / 20.0f);
                gapGain = alphaGap * gapGain + (1.0f - alphaGap) * target;
            }

            // Fill isolated holes across frequency (never lowers a bin: a plain
            // average would pull harmonic peaks down towards the floor), then
            // limit how fast gain can fall (less musical noise).
            for (std::size_t b = 0; b < bins; ++b)
            {
                const float l = raw[b > 0 ? b - 1 : b], r = raw[b + 1 < bins ? b + 1 : b];
                float v = std::max (raw[b], 0.25f * l + 0.5f * raw[b] + 0.25f * r) * gapGain;
                v = std::max (v, prevOut[b] * 0.7f);
                prevOut[b] = v;
                gain[b] = std::clamp (v, 0.0f, 1.0f);
            }
            ++frameIndex;
        }

    private:
        static constexpr int kSubWindows = 8;
        float dereverb, isolation;
        Grid g;

        float rt60 = 0.5f;
        int delayFrames = 2;
        float lateFactor = 0.0f, alphaX = 0.0f, frameDecay = 0.0f, kappa = 0.0f;
        std::vector<std::vector<float>> history;
        std::vector<float> lambdaX, lambdaR;

        bool haveNoise = false;
        std::vector<float> lambdaN, pSmooth, curMin, prevPower, prevGain, prevOut, raw;
        std::vector<std::vector<float>> subMins;
        int subLen = 1, subCount = 0, subIndex = 0;
        float gapGain = 1.0f, alphaGap = 0.0f;
        std::int64_t frameIndex = 0;
    };
} // namespace

//==============================================================================
Grid gridFor (double sampleRate)
{
    Grid g;
    g.sampleRate = sampleRate;
    g.fftSize = int (dsp::FFT::nextPowerOfTwo (std::size_t (std::max (128.0, sampleRate * 0.0213))));
    g.hop = g.fftSize / 4;
    return g;
}

std::optional<float> estimateRt60 (const AnalysisResult& a)
{
    const auto& d = a.frames.rmsDb;
    if (d.size() < 3) return std::nullopt;
    const double dt = a.frames.hopSamples / a.sampleRate;
    const float floorDb = a.noiseFloorDb;
    const auto patience = std::max<std::size_t> (1, std::size_t (0.08 / dt));   // noisy tails stall for a while

    std::vector<float> candidates;
    for (std::size_t h0 = 1; h0 + 1 < d.size(); ++h0)
    {
        // A decay starts at a local peak well above the floor.
        if (d[h0] < floorDb + 25.0f || d[h0] < d[h0 - 1] || d[h0] < d[h0 + 1]) continue;

        float runMin = d[h0];
        std::size_t lastMin = h0, h = h0 + 1;
        for (; h < d.size() && d[h] > floorDb + 5.0f && h - lastMin <= patience; ++h)
        {
            if (d[h] < runMin) { runMin = d[h]; lastMin = h; }
            else if (d[h] > runMin + 4.0f) break;   // a new onset
        }
        const float drop = d[h0] - runMin;
        if (drop < 20.0f || double (lastMin - h0) * dt < 0.04) continue;

        // Fit the decay between -5 dB and -5-25 dB (or the end of the run).
        const float top = d[h0] - 5.0f, bottom = std::max (runMin, d[h0] - 30.0f);
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        int count = 0;
        for (auto k = h0; k <= lastMin; ++k)
            if (d[k] <= top && d[k] >= bottom)
            {
                const double x = double (k - h0) * dt, y = d[k];
                sx += x; sy += y; sxx += x * x; sxy += x * y; ++count;
            }
        if (count >= 5)
        {
            const double slope = (count * sxy - sx * sy) / (count * sxx - sx * sx);   // dB per second
            if (slope < 0) candidates.push_back (float (std::clamp (-60.0 / slope, 0.1, 3.0)));
        }
        h0 = lastMin;
    }
    if (candidates.empty()) return std::nullopt;
    std::nth_element (candidates.begin(), candidates.begin() + std::ptrdiff_t (candidates.size() / 2), candidates.end());
    return candidates[candidates.size() / 2];
}

std::unique_ptr<MaskEstimator> makeDspEstimator (const RestoreSettings& settings)
{
    return std::make_unique<DspEstimator> (settings);
}

bool apply (AudioBuffer& audio, const AnalysisResult& analysis, const RestoreSettings& settings,
            const std::function<bool()>& cancel, MaskEstimator* estimator)
{
    const auto n = std::int64_t (audio.numSamples());
    if (n == 0 || (estimator == nullptr && ! settings.isActive())) return true;

    const auto g = gridFor (audio.sampleRate);
    const int N = g.fftSize;
    const auto bins = std::size_t (g.numBins());
    const auto win = sqrtHann (N);
    const dsp::FFT fft (static_cast<std::size_t> (N));
    const auto numFrames = n / g.hop + 1;

    const auto mono = audio.mixToMono();
    std::unique_ptr<MaskEstimator> own;
    if (estimator == nullptr) { own = makeDspEstimator (settings); estimator = own.get(); }
    estimator->prepare (g, analysis, mono);
    const auto active = activityPerFrame (analysis, g, numFrames);

    std::vector<std::vector<float>> out (audio.numChannels(), std::vector<float> (static_cast<std::size_t> (n), 0.0f));
    std::vector<float> norm (static_cast<std::size_t> (n), 0.0f), power (bins), gain (bins);
    std::vector<std::complex<float>> buf (static_cast<std::size_t> (N));

    for (std::int64_t f = 0; f < numFrames; ++f)
    {
        if ((f & 63) == 0 && cancel && cancel()) return false;

        frameSpectrum (mono, f, g, win, fft, buf.data());
        for (std::size_t b = 0; b < bins; ++b) power[b] = std::norm (buf[b]);
        estimator->process ({ f, power, active[std::size_t (f)] != 0 }, gain);

        const auto start = f * g.hop - N / 2;
        for (std::size_t c = 0; c < audio.numChannels(); ++c)
        {
            frameSpectrum (audio.channels[c], f, g, win, fft, buf.data());
            for (std::size_t b = 0; b < bins; ++b)
            {
                buf[b] *= gain[b];
                if (b > 0 && b < std::size_t (N / 2)) buf[std::size_t (N) - b] = std::conj (buf[b]);
            }
            fft.inverse (buf.data());
            for (int i = 0; i < N; ++i)
            {
                const auto t = start + i;
                if (t >= 0 && t < n) out[c][std::size_t (t)] += buf[std::size_t (i)].real() * win[std::size_t (i)];
            }
        }
        for (int i = 0; i < N; ++i)
        {
            const auto t = start + i;
            if (t >= 0 && t < n) norm[std::size_t (t)] += win[std::size_t (i)] * win[std::size_t (i)];
        }
    }

    for (std::size_t c = 0; c < audio.numChannels(); ++c)
        for (std::size_t t = 0; t < std::size_t (n); ++t)
            audio.channels[c][t] = norm[t] > 1e-6f ? out[c][t] / norm[t] : 0.0f;
    return true;
}
} // namespace vc::restore
