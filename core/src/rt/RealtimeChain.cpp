#include "vocalcore/rt/RealtimeChain.h"
#include "vocalcore/analysis/AnalysisTypes.h"
#include "vocalcore/cleanup/Cleanup.h"
#include "vocalcore/dsp/Biquad.h"
#include "vocalcore/dsp/FFT.h"
#include "vocalcore/dsp/KWeighting.h"
#include "vocalcore/dsp/LPC.h"
#include "vocalcore/level/Leveler.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>

namespace vc::rt
{
//==============================================================================
void Rt60Tracker::prepare (double frameSeconds)
{
    dt = frameSeconds;
    patience = std::max<std::size_t> (1, std::size_t (0.08 / dt));
    run.assign (std::size_t (3.0 / dt) + 2, 0.0f);
    reset();
}

void Rt60Tracker::reset() noexcept
{
    runLen = lastMin = 0;
    tracking = false;
    prev1 = prev2 = -200.0f;
    numCandidates = nextCandidate = 0;
    current = 0.0f;
}

void Rt60Tracker::push (float d, float floorDb) noexcept
{
    // One step of the offline scan (estimateRt60): returns false when the run ends.
    auto step = [&] () -> bool
    {
        if (d <= floorDb + 5.0f || runLen - lastMin > patience || runLen >= run.size()) return false;
        if (d < runMin) { runMin = d; lastMin = runLen; }
        else if (d > runMin + 4.0f) return false;   // a new onset
        run[runLen++] = d;
        return true;
    };

    if (tracking && ! step())
    {
        finishRun();
        tracking = false;
    }
    else if (! tracking && prev1 >= floorDb + 25.0f && prev1 >= prev2 && prev1 >= d)
    {
        // The previous frame was a peak well above the floor: a decay may start.
        run[0] = prev1;
        runLen = 1;
        runMin = prev1;
        lastMin = 0;
        tracking = true;
        if (! step()) { finishRun(); tracking = false; }
    }
    prev2 = prev1;
    prev1 = d;
}

void Rt60Tracker::finishRun() noexcept
{
    const float drop = run[0] - runMin;
    if (drop < 20.0f || double (lastMin) * dt < 0.04) return;

    const float top = run[0] - 5.0f, bottom = std::max (runMin, run[0] - 30.0f);
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    int count = 0;
    for (std::size_t k = 0; k <= lastMin; ++k)
        if (run[k] <= top && run[k] >= bottom)
        {
            const double x = double (k) * dt, y = run[k];
            sx += x; sy += y; sxx += x * x; sxy += x * y; ++count;
        }
    if (count < 5) return;
    const double slope = (count * sxy - sx * sy) / (count * sxx - sx * sx);   // dB per second
    if (! (slope < 0)) return;

    candidates[nextCandidate] = float (std::clamp (-60.0 / slope, 0.1, 3.0));
    nextCandidate = (nextCandidate + 1) % kMaxCandidates;
    numCandidates = std::min (numCandidates + 1, kMaxCandidates);

    std::array<float, kMaxCandidates> sorted {};
    std::copy (candidates.begin(), candidates.begin() + std::ptrdiff_t (numCandidates), sorted.begin());
    const auto mid = sorted.begin() + std::ptrdiff_t (numCandidates / 2);
    std::nth_element (sorted.begin(), mid, sorted.begin() + std::ptrdiff_t (numCandidates));
    current = *mid;
}

//==============================================================================
namespace
{
    constexpr double kPi = std::numbers::pi;
    constexpr int kMaxChannels = 8;

    float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
    float powerToDb (double p) noexcept { return p > 1e-20 ? float (10.0 * std::log10 (p)) : -200.0f; }
    float onePole (double seconds, double rate) noexcept { return seconds > 0 ? float (std::exp (-1.0 / (seconds * rate))) : 0.0f; }

    /** Power-of-two ring addressed by absolute sample index. */
    struct Ring
    {
        std::vector<float> d;
        std::size_t mask = 0;
        void prepare (std::size_t minSize)
        {
            const auto n = dsp::FFT::nextPowerOfTwo (std::max<std::size_t> (minSize, 2));
            d.assign (n, 0.0f);
            mask = n - 1;
        }
        void clear() noexcept { std::fill (d.begin(), d.end(), 0.0f); }
        float& operator[] (std::int64_t t) noexcept { return d[std::size_t (t) & mask]; }
        float operator[] (std::int64_t t) const noexcept { return d[std::size_t (t) & mask]; }
    };

    /** Loudness meter: K-weighted power per channel, summed, exponentially averaged. */
    struct LoudnessMeter
    {
        std::array<dsp::KWeighting, kMaxChannels> k;
        double acc = 0.0, smoothed = 0.0;
        float alpha = 0.0f;
        void prepare (double sr, double frameRate, double seconds)
        {
            for (auto& f : k) f.prepare (sr);
            alpha = onePole (seconds, frameRate);
            reset();
        }
        void reset() noexcept { for (auto& f : k) f.reset(); acc = smoothed = 0.0; }
        void add (int ch, float x) noexcept { const float y = k[std::size_t (ch)].process (x); acc += double (y) * y; }
        /** Call once per hop with the hop length. Returns the hop's mean square. */
        double endHop (int hop) noexcept
        {
            const double ms = acc / hop;
            acc = 0.0;
            smoothed = alpha * smoothed + (1.0 - alpha) * ms;
            return ms;
        }
        float lufs() const noexcept { return float (dsp::meanSquareToLufs (smoothed)); }
    };

    struct PlosiveWindow
    {
        std::int64_t start = std::numeric_limits<std::int64_t>::min() / 4;
        std::int64_t end = std::numeric_limits<std::int64_t>::min() / 4;
    };

    struct MeterAtomics
    {
        std::atomic<float> inputLufs { -120.0f }, outputLufs { -120.0f }, voiceLufs { -120.0f },
            sidechainLufs { -120.0f }, riderGainDb { 0.0f }, noiseFloorDb { -120.0f }, rt60 { 0.0f };
        std::atomic<bool> voice { false }, breath { false }, sibilance { false }, plosive { false };
        std::atomic<std::uint32_t> clicks { 0 };
    };
} // namespace

//==============================================================================
struct Chain::Impl
{
    // ---- configuration ----
    double sr = 48000.0;
    int maxChannels = 0;
    bool prepared = false;
    Settings settings;

    // ---- stage A: de-click ----
    int blk = 48, reach = 12, clickDelay = 864, lpcBlock = 480, lpcWin = 1440, lpcOrder = 28, clickPad = 24;
    std::vector<Ring> chRaw;
    Ring monoRaw, residual;
    std::vector<float> hann;
    std::vector<float> lpcFrame;
    std::array<double, 41> lpcA {}, lpcR {}, lpcTmp {};
    static constexpr int kBlockRing = 64;
    std::array<float, kBlockRing> blockMax {};
    std::array<std::int64_t, kBlockRing> blockPos {};
    float curMax = 0.0f;
    std::int64_t curPos = 0, skipUntilBlock = 0;
    cleanup::GapScratch gapScratch;
    std::vector<float> gapLinear;
    std::size_t maxContext = 0, maxGap = 0;
    float clickThresholdWords = 0.0f, clickThresholdGaps = 0.0f;

    // ---- stage B: STFT restoration + detectors ----
    restore::Grid grid;
    int N = 1024, H = 256;
    std::size_t mask = 1023;
    std::unique_ptr<dsp::FFT> fft, fft2;   // fft2: 2N, zero-padded autocorrelation
    std::vector<float> win, winAcfNorm;
    float olaScale = 0.5f;
    std::vector<std::vector<float>> inB, accum;
    std::vector<float> inMono, power, gains;
    std::vector<std::complex<float>> buf, acf;
    std::size_t posB = 0;
    int hopCount = 0;
    std::int64_t frameIndex = 0;
    restore::DspEstimator estimator;
    Rt60Tracker rt60;
    float appliedRt60 = 0.0f;
    int hfBin = 0, lagMin = 2, lagMax = 512;
    std::vector<float> deEssWeight;   // 0 below the crossover, 1 above (smooth over one octave)

    // detector state (frame rate)
    double frameSec = 256.0 / 48000.0;
    float floorDb = -120.0f, runningMin = 200.0f, subMin = 200.0f;
    std::array<float, 10> subMins {};
    int subFrames = 94, subCount = 0, subFilled = 0, subIndex = 0;
    bool floorKnown = false;
    float typicalVoicedDb = -20.0f;
    bool haveTypical = false;
    float alphaTypical = 0.0f, alphaTypicalUp = 0.0f, voicedSum = 0.0f;
    int voicedCount = 0, typicalInitFrames = 38;
    bool vad = false;
    int vadHang = 0, vadHangFrames = 12;
    bool sibilant = false;
    int sibRun = 0, sibMaxFrames = 113;
    int breathRun = 0, breathMinFrames = 8;
    bool breath = false;

    // ---- plosive detector (1 ms blocks on stage A output) ----
    dsp::Biquad plLp1, plLp2;
    double lfAcc = 0.0, fullAcc = 0.0;
    static constexpr int kPlRing = 256;
    std::array<float, kPlRing> lfDb {};
    std::array<double, kPlRing> lfE {}, fullE {};
    enum class PlState { Idle, Candidate, Active } plState = PlState::Idle;
    std::int64_t plStart = 0, plCooldown = 0;
    float plPeak = -200.0f;
    std::array<PlosiveWindow, 2> plWindows {};
    int plNewest = 0;
    std::int64_t plPre = 240, plPost = 960;

    // ---- stage C: per-channel filters and gains ----
    struct ChannelC
    {
        dsp::Biquad plHp1, plHp2;
    };
    std::array<ChannelC, kMaxChannels> chC;
    double plCutoff = -1.0;
    float plMix = 0.0f;
    float outGain = 1.0f, outTarget = 1.0f, alphaOut = 0.0f;
    float deltaMix = 0.0f, deltaStep = 0.0f;

    // ---- rider ----
    LoudnessMeter riderMeter, scMeter, inMeter, outMeter;
    double voicePower = 0.0;
    bool haveVoiceLevel = false;
    float typicalLoudness = -120.0f;
    bool haveTypicalLoudness = false;
    float alphaTypLoud = 0.0f;
    float heldGainDb = 0.0f, riderDb = 0.0f, riderFrom = 1.0f, riderTo = 1.0f;
    int riderStep = 0;

    // ---- latency and dry path ----
    int latency = 0;
    std::vector<Ring> dry;
    std::int64_t t = 0;   // input samples so far

    MeterAtomics meters;

    //==========================================================================
    void prepare (double sampleRate, int /*maxBlock*/, int channels)
    {
        sr = sampleRate;
        maxChannels = std::clamp (channels, 1, kMaxChannels);

        // Stage A
        blk = std::max (1, int (std::lround (sr * 0.001)));
        reach = 12;
        clickDelay = (reach + 6) * blk;
        lpcBlock = std::max (1, int (std::lround (sr * 0.010)));
        lpcWin = std::max (64, int (std::lround (sr * 0.030)));
        lpcOrder = std::clamp (int (sr / 2000.0) + 4, 12, 40);
        clickPad = int (sr * 0.0005);
        maxGap = std::size_t (6 * blk + 1 + 2 * clickPad + 2);
        maxContext = std::max<std::size_t> (4 * maxGap, std::size_t (0.01 * sr));
        const auto ringSize = std::size_t (clickDelay + lpcWin) + 2 * maxContext + maxGap + 64;
        chRaw.assign (std::size_t (maxChannels), {});
        for (auto& r : chRaw) r.prepare (ringSize);
        monoRaw.prepare (ringSize);
        residual.prepare (ringSize);
        hann.resize (std::size_t (lpcWin));
        for (int i = 0; i < lpcWin; ++i) hann[std::size_t (i)] = float (0.5 - 0.5 * std::cos (2 * kPi * i / lpcWin));
        lpcFrame.assign (std::size_t (lpcWin), 0.0f);
        gapScratch.prepare (maxContext, maxGap, 32);
        gapLinear.assign (2 * maxContext + maxGap, 0.0f);

        // Stage B
        grid = restore::gridFor (sr);
        N = grid.fftSize;
        H = grid.hop;
        mask = std::size_t (N - 1);
        fft = std::make_unique<dsp::FFT> (std::size_t (N));
        win = restore::sqrtHannWindow (N);
        double wsum = 0.0;
        for (auto w : win) wsum += double (w) * w;
        olaScale = float (H / wsum);   // sum of w^2 over the overlapping frames is wsum / H
        inB.assign (std::size_t (maxChannels), std::vector<float> (std::size_t (N), 0.0f));
        accum.assign (std::size_t (maxChannels), std::vector<float> (std::size_t (N), 0.0f));
        inMono.assign (std::size_t (N), 0.0f);
        power.assign (std::size_t (grid.numBins()), 0.0f);
        gains.assign (std::size_t (grid.numBins()), 1.0f);
        buf.assign (std::size_t (N), {});
        acf.assign (std::size_t (2 * N), {});
        fft2 = std::make_unique<dsp::FFT> (std::size_t (2 * N));
        estimator.prepareStreaming (grid, 0.5f);
        frameSec = H / sr;
        rt60.prepare (frameSec);
        hfBin = int (std::ceil (4500.0 * N / sr));
        deEssWeight.assign (std::size_t (grid.numBins()), 0.0f);
        for (int b = 0; b < grid.numBins(); ++b)
        {
            const double f = b * sr / N, lo = cleanup::kDeEssCrossoverHz / std::sqrt (2.0), hi = cleanup::kDeEssCrossoverHz * std::sqrt (2.0);
            const double u = std::clamp ((std::log2 (std::max (f, 1.0)) - std::log2 (lo)) / (std::log2 (hi) - std::log2 (lo)), 0.0, 1.0);
            deEssWeight[std::size_t (b)] = float (0.5 - 0.5 * std::cos (kPi * u));
        }
        lagMin = std::max (2, int (sr / 1000.0));
        lagMax = std::min (N / 2, int (sr / 70.0));

        // Window autocorrelation (Boersma): periodicity is corrected by it.
        winAcfNorm.assign (std::size_t (N / 2 + 1), 1.0f);
        std::fill (acf.begin(), acf.end(), std::complex<float> {});
        for (int i = 0; i < N; ++i) acf[std::size_t (i)] = { win[std::size_t (i)], 0.0f };
        fft2->forward (acf.data());
        for (auto& c : acf) c = { std::norm (c), 0.0f };
        fft2->inverse (acf.data());
        for (int lag = 0; lag <= N / 2; ++lag)
            winAcfNorm[std::size_t (lag)] = std::max (1e-3f, acf[std::size_t (lag)].real() / acf[0].real());

        subFrames = std::max (1, int (0.5 / frameSec));
        alphaTypical = onePole (4.0, 1.0 / frameSec);
        alphaTypicalUp = onePole (0.5, 1.0 / frameSec);
        typicalInitFrames = std::max (1, int (0.2 / frameSec));
        vadHangFrames = std::max (1, int (std::lround (0.06 / frameSec)));
        sibMaxFrames = int (0.6 / frameSec);
        breathMinFrames = std::max (1, int (std::lround (0.04 / frameSec)));

        // Plosives
        plLp1.setCoeffs (dsp::BiquadCoeffs::lowPass (sr, 100.0));
        plLp2.setCoeffs (dsp::BiquadCoeffs::lowPass (sr, 100.0));
        plPre = std::int64_t (sr * 0.005);
        plPost = std::int64_t (sr * 0.020);

        // Stage C
        plCutoff = -1.0;
        alphaOut = onePole (0.02, sr);
        deltaStep = float (1.0 / (0.01 * sr));

        // Meters and rider
        const double frameRate = 1.0 / frameSec;
        riderMeter.prepare (sr, frameRate, 0.4);
        scMeter.prepare (sr, frameRate, 0.4);
        inMeter.prepare (sr, frameRate, 0.4);
        outMeter.prepare (sr, frameRate, 0.4);
        alphaTypLoud = onePole (5.0, frameRate);

        latency = clickDelay + N;
        dry.assign (std::size_t (maxChannels), {});
        for (auto& r : dry) r.prepare (std::size_t (latency) + 1);

        prepared = true;
        applySettings (true);
        reset();
    }

    void reset() noexcept
    {
        for (auto& r : chRaw) r.clear();
        monoRaw.clear();
        residual.clear();
        std::fill (lpcA.begin(), lpcA.end(), 0.0);
        lpcA[0] = 1.0;
        blockMax.fill (0.0f);
        blockPos.fill (0);
        curMax = 0.0f;
        curPos = 0;
        skipUntilBlock = 0;

        for (auto& v : inB) std::fill (v.begin(), v.end(), 0.0f);
        for (auto& v : accum) std::fill (v.begin(), v.end(), 0.0f);
        std::fill (inMono.begin(), inMono.end(), 0.0f);
        posB = 0;
        hopCount = 0;
        frameIndex = 0;
        estimator.reset();
        estimator.setRt60 (0.5f);
        rt60.reset();
        appliedRt60 = 0.0f;

        floorDb = -120.0f;
        runningMin = subMin = 200.0f;
        subMins.fill (200.0f);
        subCount = subFilled = subIndex = 0;
        floorKnown = false;
        typicalVoicedDb = -20.0f;
        haveTypical = false;
        voicedSum = 0.0f;
        voicedCount = 0;
        vad = false;
        vadHang = 0;
        sibilant = false;
        sibRun = 0;
        breathRun = 0;
        breath = false;

        plLp1.reset();
        plLp2.reset();
        lfAcc = fullAcc = 0.0;
        lfDb.fill (-200.0f);
        lfE.fill (0.0);
        fullE.fill (0.0);
        plState = PlState::Idle;
        plCooldown = 0;
        plWindows = {};

        for (auto& c : chC) { c.plHp1.reset(); c.plHp2.reset(); }
        outGain = outTarget;
        deltaMix = settings.delta ? 1.0f : 0.0f;

        riderMeter.reset();
        scMeter.reset();
        inMeter.reset();
        outMeter.reset();
        voicePower = 0.0;
        haveVoiceLevel = false;
        haveTypicalLoudness = false;
        typicalLoudness = -120.0f;
        heldGainDb = riderDb = 0.0f;
        riderFrom = riderTo = 1.0f;
        riderStep = 0;

        for (auto& r : dry) r.clear();
        t = 0;
        meters.clicks.store (0, std::memory_order_relaxed);
    }

    void applySettings (bool force) noexcept
    {
        const auto& c = settings.cleanup;
        const AnalysisSettings defaults;
        clickThresholdWords = cleanup::clickThreshold (c.clickInWordsPercent, defaults);
        clickThresholdGaps = cleanup::clickThreshold (c.clickBetweenPercent, defaults);

        const float amount = std::clamp (c.plosivePercent, 0.0f, 100.0f) / 100.0f;
        plMix = std::min (1.0f, 2.0f * amount);
        const double cutoff = std::clamp (60.0 + 120.0 * amount, 60.0, 300.0);
        if (force || cutoff != plCutoff)
        {
            plCutoff = cutoff;
            for (auto& ch : chC)
            {
                ch.plHp1.setCoeffs (dsp::BiquadCoeffs::highPass (sr, cutoff));
                ch.plHp2.setCoeffs (dsp::BiquadCoeffs::highPass (sr, cutoff));
            }
        }
        outTarget = dbToGain (c.outputGainDb);
        estimator.setAmounts (settings.restore);
    }

    //==========================================================================
    // Stage A

    void recomputeLpc() noexcept
    {
        for (int i = 0; i < lpcWin; ++i)
            lpcFrame[std::size_t (i)] = monoRaw[t - lpcWin + 1 + i] * hann[std::size_t (i)];
        dsp::lpcCoefficientsInto (lpcFrame.data(), std::size_t (lpcWin), lpcOrder, lpcA.data(), lpcR.data(), lpcTmp.data());
    }

    void evaluateClick (std::int64_t lastBlock, int numChannels) noexcept
    {
        const auto b = lastBlock - reach;
        if (b < reach || b < skipUntilBlock) return;
        auto bm = [this] (std::int64_t k) { return blockMax[std::size_t (k % kBlockRing)]; };
        if (bm (b) < bm (b - 1) || bm (b) < bm (b + 1)) return;

        float neighbourhood = 0.0f;
        for (auto k = b - reach; k <= b + reach; ++k)
            if (k + 1 < b || k > b + 1) neighbourhood = std::max (neighbourhood, bm (k));
        neighbourhood = std::max (neighbourhood, dbToGain (floorDb));

        const float threshold = vad ? clickThresholdWords : clickThresholdGaps;
        if (! (bm (b) / neighbourhood >= threshold)) return;

        // Extent: where |residual| falls below a quarter of the neighbourhood level.
        const auto p = blockPos[std::size_t (b % kBlockRing)];
        auto s = p, e = p;
        const float edge = neighbourhood * 0.25f + 1e-9f;
        while (p - s < 3 * blk && std::abs (residual[s - 1]) > edge) --s;
        while (e - p < 3 * blk && e + 1 <= t && std::abs (residual[e + 1]) > edge) ++e;

        auto gs = s - clickPad, ge = std::min (e + 1 + clickPad, t + 1);
        gs = std::max (gs, t - clickDelay + 1);   // never touch audio that has been output
        const auto len = ge - gs;
        if (len <= 0 || std::size_t (len) > maxGap) return;

        const auto ctx = std::min<std::int64_t> (std::max<std::int64_t> (4 * len, std::int64_t (0.01 * sr)), std::int64_t (maxContext));
        const auto left = ctx, right = std::min (ctx, t + 1 - ge);
        const auto total = std::size_t (left + len + right);
        for (int c = 0; c < numChannels; ++c)
        {
            auto& ring = chRaw[std::size_t (c)];
            for (std::size_t i = 0; i < total; ++i) gapLinear[i] = ring[gs - left + std::int64_t (i)];
            cleanup::interpolateGap ({ gapLinear.data(), total }, left, left + len, sr, gapScratch);
            for (std::int64_t i = 0; i < len; ++i) ring[gs + i] = gapLinear[std::size_t (left + i)];
        }
        skipUntilBlock = b + 3;
        meters.clicks.fetch_add (1, std::memory_order_relaxed);
    }

    //==========================================================================
    // Plosive detector, one call per completed 1 ms block of stage A output.

    void plosiveBlock (std::int64_t B) noexcept
    {
        const auto i = std::size_t (B % kPlRing);
        lfE[i] = lfAcc / blk;
        fullE[i] = fullAcc / blk;
        lfDb[i] = powerToDb (lfE[i]);
        lfAcc = fullAcc = 0.0;
        auto at = [this] (std::int64_t k) { return lfDb[std::size_t (k % kPlRing)]; };

        switch (plState)
        {
            case PlState::Idle:
            {
                if (B < 60 || B < plCooldown) break;
                std::array<float, 50> w {};
                for (int k = 0; k < 50; ++k) w[std::size_t (k)] = at (B - 60 + k);
                std::nth_element (w.begin(), w.begin() + 25, w.end());
                const float before = w[25];
                const AnalysisSettings s;
                if (at (B) - before >= s.plosiveRiseDb && at (B) >= floorDb + 15.0f)
                {
                    plState = PlState::Candidate;
                    plStart = B;
                    plPeak = at (B);
                }
                break;
            }
            case PlState::Candidate:
            {
                plPeak = std::max (plPeak, at (B));
                if (B < plStart + 9) break;   // judge the burst on its first 10 ms
                double sl = 0, sf = 1e-20;
                for (auto k = plStart; k <= B; ++k) { sl += lfE[std::size_t (k % kPlRing)]; sf += fullE[std::size_t (k % kPlRing)]; }
                if (float (sl / sf) >= AnalysisSettings().plosiveLfRatio && ! sibilant)
                {
                    plState = PlState::Active;
                    plNewest = 1 - plNewest;
                    plWindows[std::size_t (plNewest)] = { (plStart - 3) * blk, std::numeric_limits<std::int64_t>::max() / 4 };
                }
                else
                {
                    plState = PlState::Idle;
                    plCooldown = B;
                }
                break;
            }
            case PlState::Active:
            {
                if (B < plStart + 30) plPeak = std::max (plPeak, at (B));
                if (at (B) < plPeak - 18.0f || B >= plStart + 150)
                {
                    plWindows[std::size_t (plNewest)].end = B * blk;
                    plState = PlState::Idle;
                    plCooldown = B + 20;
                }
                break;
            }
        }
    }

    float plosiveWeight (std::int64_t s) const noexcept
    {
        float w = 0.0f;
        for (const auto& p : plWindows)
            w = std::max (w, cleanup::fadeWeight (s, p.start, p.end, plPre, plPost));
        return w;
    }

    //==========================================================================
    // Stage B: one STFT frame of stage A output, detectors, rider.

    void updateFloor (float d) noexcept
    {
        if (d < -140.0f) return;   // digital silence (and the empty pipeline) says nothing about the floor
        runningMin = std::min (runningMin, d);
        subMin = std::min (subMin, d);
        if (++subCount >= subFrames)
        {
            subMins[std::size_t (subIndex)] = subMin;
            subIndex = (subIndex + 1) % int (subMins.size());
            subFilled = std::min (subFilled + 1, int (subMins.size()));
            subMin = 200.0f;
            subCount = 0;
            float rawMin = 200.0f;
            for (int k = 0; k < subFilled; ++k) rawMin = std::min (rawMin, subMins[std::size_t (k)]);
            const float candidate = rawMin + 1.5f;
            // Falls at once, rises at most 1 dB per half second (long notes).
            floorDb = floorKnown ? std::min (candidate, floorDb + 1.0f) : candidate;
            floorKnown = true;
        }
        else if (! floorKnown)
            floorDb = runningMin + 1.5f;
        else if (d + 1.5f < floorDb)
            floorDb = d + 1.5f;
        if (haveTypical) floorDb = std::min (floorDb, typicalVoicedDb - 20.0f);
    }

    void processFrame (int numChannels) noexcept
    {
        // --- mono analysis frame ---
        double e = 0.0, wsum = 0.0;
        for (int i = 0; i < N; ++i)
        {
            const float w = win[std::size_t (i)];
            const float x = inMono[(posB + std::size_t (i)) & mask] * w;
            buf[std::size_t (i)] = { x, 0.0f };
            acf[std::size_t (i)] = { x, 0.0f };
            acf[std::size_t (N + i)] = {};
            e += double (x) * x;
            wsum += double (w) * w;
        }
        const float d = powerToDb (e / wsum);
        fft->forward (buf.data());
        const auto bins = std::size_t (N / 2 + 1);
        double total = 0.0, hf = 0.0;
        for (std::size_t b = 0; b < bins; ++b)
        {
            power[b] = std::norm (buf[b]);
            if (b >= 1) total += power[b];
            if (int (b) >= hfBin) hf += power[b];
        }
        const float hfRatio = total > 1e-20 ? float (hf / total) : 0.0f;

        // Periodicity: autocorrelation (zero-padded, so no wrap-around) over
        // the window's own autocorrelation (Boersma 1993).
        fft2->forward (acf.data());
        for (auto& c : acf) c = { std::norm (c), 0.0f };
        fft2->inverse (acf.data());
        float periodicity = 0.0f;
        const float r0 = acf[0].real();
        if (r0 > 1e-20f)
            for (int lag = lagMin; lag <= lagMax; ++lag)
                periodicity = std::max (periodicity, acf[std::size_t (lag)].real() / r0 / winAcfNorm[std::size_t (lag)]);
        periodicity = std::clamp (periodicity, 0.0f, 1.0f);

        // --- trackers (only once the frame holds real input, not the empty pipeline) ---
        const bool primed = (frameIndex + 1) * H >= clickDelay + N;
        if (primed) updateFloor (d);
        const AnalysisSettings as;
        const bool voiced = periodicity >= as.voicedPeriodicity && d > floorDb + as.vadOnDb;
        if (voiced && ! haveTypical)
        {
            // Typical voiced level: the mean of the first 0.2 s of voiced frames
            // (one stray periodic frame must not set it), then a tracker that
            // rises within half a second and falls over four, so quiet word
            // endings don't drag it down.
            voicedSum += d;
            if (++voicedCount >= typicalInitFrames)
            {
                typicalVoicedDb = voicedSum / float (voicedCount);
                haveTypical = true;
            }
        }
        else if (voiced)
        {
            const float a = d > typicalVoicedDb ? alphaTypicalUp : alphaTypical;
            typicalVoicedDb = a * typicalVoicedDb + (1.0f - a) * d;
        }
        if (d > floorDb + as.vadOnDb || (vad && d > floorDb + as.vadOffDb)) { vad = true; vadHang = vadHangFrames; }
        else if (vadHang > 0) --vadHang;
        else vad = false;

        const bool sibNow = hfRatio >= as.sibilanceHfRatio && periodicity < as.voicedPeriodicity + 0.15f && d > floorDb + as.vadOffDb;
        sibRun = sibNow ? sibRun + 1 : 0;
        sibilant = sibNow && sibRun <= sibMaxFrames;   // sustained noise is not a sibilant

        const bool breathNow = ! sibNow && plState != PlState::Active
                            && d > floorDb + 4.0f && d < typicalVoicedDb - 10.0f
                            && periodicity < as.voicedPeriodicity && hfRatio < as.sibilanceHfRatio;
        breathRun = breathNow ? breathRun + 1 : 0;
        breath = breathRun >= breathMinFrames;

        if (primed) rt60.push (d, floorDb);
        if (const float r = rt60.estimate(); r > 0.0f && std::abs (r - appliedRt60) > 0.02f)
        {
            appliedRt60 = r;
            estimator.setRt60 (r);
        }

        // --- clean-up gains for this frame (de-ess above the crossover, breath broadband) ---
        const auto& cs = settings.cleanup;
        const float sibGain = sibilant ? dbToGain (std::min (0.0f, cs.sibilanceGainDb)) : 1.0f;
        const float brGain = breath ? dbToGain (std::min (0.0f, cs.breathGainDb)) : 1.0f;

        // --- restoration ---
        estimator.process ({ frameIndex, power, vad }, gains);
        const bool restoreOn = settings.restore.isActive();
        const bool gainsOn = restoreOn || sibGain < 1.0f || brGain < 1.0f;
        if (gainsOn)
            for (std::size_t b = 0; b < bins; ++b)
            {
                float g = restoreOn ? gains[b] : 1.0f;
                g *= brGain * (1.0f + (sibGain - 1.0f) * deEssWeight[b]);
                gains[b] = g;
            }
        for (int c = 0; c < numChannels; ++c)
        {
            const auto& in = inB[std::size_t (c)];
            for (int i = 0; i < N; ++i)
                buf[std::size_t (i)] = { in[(posB + std::size_t (i)) & mask] * win[std::size_t (i)], 0.0f };
            fft->forward (buf.data());
            if (gainsOn)
                for (std::size_t b = 0; b < bins; ++b) buf[b] *= gains[b];
            for (std::size_t b = 1; b + 1 < bins; ++b) buf[std::size_t (N) - b] = std::conj (buf[b]);
            fft->inverse (buf.data());
            auto& acc = accum[std::size_t (c)];
            for (int i = 0; i < N; ++i)
                acc[(posB + std::size_t (i)) & mask] += buf[std::size_t (i)].real() * win[std::size_t (i)] * olaScale;
        }

        // --- rider ---
        const double hopPower = riderMeter.endHop (H);
        const auto& lv = settings.leveler;
        const float speed = std::clamp (lv.speedPercent, 0.0f, 100.0f) / 100.0f;
        const bool measure = vad && ! sibilant && ! breath && plState != PlState::Active && d > floorDb + as.vadOnDb;
        if (measure)
        {
            const float alphaL = onePole (0.4 - 0.35 * speed, 1.0 / frameSec);
            voicePower = haveVoiceLevel ? alphaL * voicePower + (1.0f - alphaL) * hopPower : hopPower;
            haveVoiceLevel = true;
            const float lufs = float (dsp::meanSquareToLufs (voicePower));
            typicalLoudness = haveTypicalLoudness ? alphaTypLoud * typicalLoudness + (1.0f - alphaTypLoud) * lufs : lufs;
            haveTypicalLoudness = true;
        }
        const double scPower = scMeter.endHop (H);
        (void) scPower;
        const float scLufs = scMeter.lufs();

        float desired = 0.0f;
        if (lv.enabled && haveVoiceLevel)
        {
            const float level = float (dsp::meanSquareToLufs (voicePower));
            const float target = settings.useSidechain && scLufs > -60.0f ? scLufs + settings.sidechainOffsetDb : lv.targetLufs;
            const float keep = std::clamp (lv.preservePercent, 0.0f, 100.0f) / 100.0f;
            const float range = std::max (0.0f, lv.rangeDb);
            if (measure || vad)
            {
                desired = std::clamp ((target - typicalLoudness) + (1.0f - keep) * (typicalLoudness - level), -range, range);
                heldGainDb = desired;
            }
            else
                desired = std::min (heldGainDb, 0.0f);   // never boost gaps
        }
        // Gaps release within ~30 ms whatever the speed: no boosted noise or bleed.
        const float alphaG = onePole (desired < riderDb && ! vad ? std::min (0.03, level::smoothingSecondsForSpeed (lv.speedPercent))
                                                                : level::smoothingSecondsForSpeed (lv.speedPercent),
                                      1.0 / frameSec);
        riderDb = alphaG * riderDb + (1.0f - alphaG) * desired;
        riderFrom = riderTo;
        riderTo = dbToGain (riderDb);
        riderStep = 0;

        inMeter.endHop (H);
        outMeter.endHop (H);

        // --- meters ---
        meters.inputLufs.store (inMeter.lufs(), std::memory_order_relaxed);
        meters.outputLufs.store (outMeter.lufs(), std::memory_order_relaxed);
        meters.voiceLufs.store (haveVoiceLevel ? float (dsp::meanSquareToLufs (voicePower)) : -120.0f, std::memory_order_relaxed);
        meters.sidechainLufs.store (scLufs, std::memory_order_relaxed);
        meters.riderGainDb.store (riderDb, std::memory_order_relaxed);
        meters.noiseFloorDb.store (floorDb, std::memory_order_relaxed);
        meters.rt60.store (rt60.estimate(), std::memory_order_relaxed);
        meters.voice.store (vad, std::memory_order_relaxed);
        meters.breath.store (breath, std::memory_order_relaxed);
        meters.sibilance.store (sibilant, std::memory_order_relaxed);
        meters.plosive.store (plState == PlState::Active, std::memory_order_relaxed);

        ++frameIndex;
    }

    //==========================================================================
    /** NaN or Inf from a misbehaving plug-in upstream would stay in every
        filter and tracker for good: treat it as silence. Anything beyond
        +36 dBFS is clipped there for the same reason. */
    static float sanitize (float x) noexcept
    {
        constexpr float limit = 64.0f;
        return std::isfinite (x) ? std::clamp (x, -limit, limit) : 0.0f;
    }

    void process (float* const* ch, int numChannels, int n, const float* const* sc, int numSc) noexcept
    {
        numChannels = std::clamp (numChannels, 0, maxChannels);
        if (numChannels == 0) return;
        numSc = std::clamp (numSc, 0, kMaxChannels);
        const float invCh = 1.0f / float (numChannels);
        const float deltaTarget = settings.delta ? 1.0f : 0.0f;

        for (int i = 0; i < n; ++i)
        {
            // ---------------- input, dry path, meters ----------------
            float mono = 0.0f;
            for (int c = 0; c < numChannels; ++c)
            {
                const float x = sanitize (ch[c][i]);
                chRaw[std::size_t (c)][t] = x;
                dry[std::size_t (c)][t] = x;
                inMeter.add (c, x);
                mono += x;
            }
            mono *= invCh;
            for (int c = 0; c < numSc; ++c)
                if (sc != nullptr && sc[c] != nullptr) scMeter.add (c, sanitize (sc[c][i]));

            // ---------------- stage A: de-click ----------------
            monoRaw[t] = mono;
            if (t % lpcBlock == 0 && t >= lpcWin) recomputeLpc();
            double r = mono;
            for (int k = 1; k <= lpcOrder; ++k) r += lpcA[std::size_t (k)] * monoRaw[t - k];
            residual[t] = float (r);
            if (std::abs (float (r)) > curMax) { curMax = std::abs (float (r)); curPos = t; }
            if ((t + 1) % blk == 0)
            {
                const auto L = (t + 1) / blk - 1;
                blockMax[std::size_t (L % kBlockRing)] = curMax;
                blockPos[std::size_t (L % kBlockRing)] = curPos;
                curMax = 0.0f;
                evaluateClick (L, numChannels);
            }

            const auto tA = t - clickDelay;   // index of the stage A output sample
            float monoA = 0.0f;
            std::array<float, kMaxChannels> a {};
            for (int c = 0; c < numChannels; ++c)
            {
                a[std::size_t (c)] = tA >= 0 ? chRaw[std::size_t (c)][tA] : 0.0f;
                monoA += a[std::size_t (c)];
                riderMeter.add (c, a[std::size_t (c)]);
            }
            monoA *= invCh;

            // Plosive features on stage A output, 1 ms blocks.
            if (tA >= 0)
            {
                const float lf = plLp2.process (plLp1.process (monoA));
                lfAcc += double (lf) * lf;
                fullAcc += double (monoA) * monoA;
                if ((tA + 1) % blk == 0) plosiveBlock ((tA + 1) / blk - 1);
            }

            // ---------------- stage B: STFT ----------------
            std::array<float, kMaxChannels> b {};
            for (int c = 0; c < numChannels; ++c)
            {
                inB[std::size_t (c)][posB] = a[std::size_t (c)];
                auto& acc = accum[std::size_t (c)];
                b[std::size_t (c)] = acc[posB];
                acc[posB] = 0.0f;
            }
            inMono[posB] = monoA;
            posB = (posB + 1) & mask;

            // ---------------- stage C: event gains, rider, output ----------------
            const auto s = tA - N;   // stage A index of the sample leaving stage B
            const float wP = plosiveWeight (s) * plMix;
            outGain = alphaOut * outGain + (1.0f - alphaOut) * outTarget;
            const float rider = riderFrom + (riderTo - riderFrom) * std::min (1.0f, float (riderStep++) / float (H));
            if (deltaMix != deltaTarget)
                deltaMix = deltaTarget > deltaMix ? std::min (deltaTarget, deltaMix + deltaStep) : std::max (deltaTarget, deltaMix - deltaStep);

            for (int c = 0; c < numChannels; ++c)
            {
                auto& f = chC[std::size_t (c)];
                float y = b[std::size_t (c)];
                const float hp = f.plHp2.process (f.plHp1.process (y));
                y += wP * (hp - y);

                const float dryS = t >= latency ? dry[std::size_t (c)][t - latency] : 0.0f;
                const float wet = y * rider * outGain;
                const float out = deltaMix <= 0.0f ? wet : (1.0f - deltaMix) * wet + deltaMix * (dryS - y);
                outMeter.add (c, out);
                ch[c][i] = out;
            }

            if (++hopCount == H)
            {
                hopCount = 0;
                processFrame (numChannels);
            }
            ++t;
        }
    }
};

//==============================================================================
Chain::Chain() : impl (std::make_unique<Impl>()) {}
Chain::~Chain() = default;

void Chain::prepare (double sampleRate, int maxBlockSize, int maxChannels) { impl->prepare (sampleRate, maxBlockSize, maxChannels); }
void Chain::reset() noexcept { if (impl->prepared) impl->reset(); }
int Chain::latencySamples() const noexcept { return impl->prepared ? impl->latency : 0; }

void Chain::setSettings (const Settings& s) noexcept
{
    if (s == impl->settings) return;
    impl->settings = s;
    if (impl->prepared) impl->applySettings (false);
}

void Chain::process (float* const* channels, int numChannels, int numSamples, const float* const* sidechain, int numSc) noexcept
{
    if (impl->prepared) impl->process (channels, numChannels, numSamples, sidechain, numSc);
}

MeterValues Chain::meters() const noexcept
{
    const auto& m = impl->meters;
    constexpr auto o = std::memory_order_relaxed;
    MeterValues v;
    v.inputLufs = m.inputLufs.load (o);
    v.outputLufs = m.outputLufs.load (o);
    v.voiceLufs = m.voiceLufs.load (o);
    v.sidechainLufs = m.sidechainLufs.load (o);
    v.riderGainDb = m.riderGainDb.load (o);
    v.noiseFloorDb = m.noiseFloorDb.load (o);
    v.rt60 = m.rt60.load (o);
    v.voice = m.voice.load (o);
    v.breath = m.breath.load (o);
    v.sibilance = m.sibilance.load (o);
    v.plosive = m.plosive.load (o);
    v.clicksRepaired = m.clicks.load (o);
    return v;
}
} // namespace vc::rt
