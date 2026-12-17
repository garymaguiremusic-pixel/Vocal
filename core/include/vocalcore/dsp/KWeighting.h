#pragma once

#include "Biquad.h"

namespace vc::dsp
{
/** ITU-R BS.1770-4 K-weighting (high-shelf "pre-filter" + RLB high-pass),
    designed from the analog prototypes for any sample rate. At 48 kHz the
    coefficients match the published table. */
class KWeighting
{
public:
    explicit KWeighting (double sampleRate = 48000.0) { prepare (sampleRate); }

    void prepare (double sampleRate);
    void reset() noexcept { shelf.reset(); highPass.reset(); }
    float process (float x) noexcept { return highPass.process (shelf.process (x)); }

    static BiquadCoeffs shelfCoeffs (double sampleRate);
    static BiquadCoeffs highPassCoeffs (double sampleRate);

private:
    Biquad shelf, highPass;
};

/** Loudness in LUFS from a mean-square value of K-weighted samples (mono). */
inline double meanSquareToLufs (double meanSquare)
{
    return meanSquare > 1e-20 ? -0.691 + 10.0 * std::log10 (meanSquare) : -200.0;
}
} // namespace vc::dsp
