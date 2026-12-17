#pragma once

#include "vocalcore/AudioBuffer.h"
#include "vocalcore/analysis/AnalysisTypes.h"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

/** De-reverb and vocal isolation (M6).

    Classical DSP: late-reverb suppression with a blind RT60 estimate
    (Lebart / Habets exponential-decay model), plus a decision-directed Wiener
    noise gain from minimum statistics and the shared voice-activity map,
    plus extra reduction of bleed and noise between phrases.

    Gains are estimated from the mono mix and applied to every channel, so the
    stereo image is kept. The estimator sits behind MaskEstimator, so a learned
    mask (trained only on commercially licensed data) can replace it later
    without touching the renderer. */
namespace vc
{
struct RestoreSettings
{
    float dereverbPercent = 0.0f;
    float isolationPercent = 0.0f;

    bool operator== (const RestoreSettings&) const = default;
    bool isActive() const noexcept { return dereverbPercent > 0.0f || isolationPercent > 0.0f; }
};
} // namespace vc

namespace vc::restore
{
/** STFT used by restoration: ~21 ms frames, 75 % overlap (1024/256 at 48 kHz). */
struct Grid
{
    int fftSize = 1024;
    int hop = 256;
    double sampleRate = 48000.0;
    int numBins() const noexcept { return fftSize / 2 + 1; }
};
Grid gridFor (double sampleRate);

/** Blind reverberation-time estimate from the take's free decays (phrase and
    word endings). Nothing if the take has no usable decay. */
std::optional<float> estimateRt60 (const AnalysisResult& analysis);

/** Per-frame input to a mask estimator. */
struct FrameContext
{
    std::int64_t frame = 0;                // frame index (centre = frame * hop)
    std::span<const float> power;          // |X|^2 of the mono mix, numBins values
    bool voiceActive = true;               // inside the analysis' activity regions
};

/** Produces a gain per bin (0-1) for each frame, in time order. */
class MaskEstimator
{
public:
    virtual ~MaskEstimator() = default;
    /** Called once per render before the first frame. */
    virtual void prepare (const Grid& grid, const AnalysisResult& analysis, std::span<const float> mono) = 0;
    virtual void process (const FrameContext& frame, std::span<float> gainOut) = 0;
};

/** The built-in DSP estimator: Habets late-reverb suppression plus a
    decision-directed Wiener gain from minimum statistics.

    prepare() sets it up for a whole take (offline). prepareStreaming() sets
    it up without an analysis for the real-time chain; after that, process(),
    setAmounts() and setRt60() never allocate. */
class DspEstimator final : public MaskEstimator
{
public:
    explicit DspEstimator (const RestoreSettings& settings = {});

    void prepare (const Grid& grid, const AnalysisResult& analysis, std::span<const float> mono) override;
    void prepareStreaming (const Grid& grid, float rt60Seconds = 0.5f);
    void reset() noexcept;
    void process (const FrameContext& frame, std::span<float> gainOut) override;

    void setAmounts (const RestoreSettings& settings) noexcept;
    void setRt60 (float seconds) noexcept;
    float getRt60() const noexcept { return rt60; }

private:
    void allocate (const Grid& grid);

    static constexpr int kSubWindows = 8;
    float dereverb = 0.0f, isolation = 0.0f;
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

/** The built-in DSP estimator for these settings. */
std::unique_ptr<MaskEstimator> makeDspEstimator (const RestoreSettings& settings);

/** Square-root periodic Hann window (perfect reconstruction at 75 % overlap). */
std::vector<float> sqrtHannWindow (int size);

/** Applies restoration to the take in place. Settings at 0 % leave the audio
    untouched. `estimator` overrides the built-in one (tests, future models).
    Returns false if cancelled. */
bool apply (AudioBuffer& audio, const AnalysisResult& analysis, const RestoreSettings& settings,
            const std::function<bool()>& cancel = {}, MaskEstimator* estimator = nullptr);
} // namespace vc::restore
