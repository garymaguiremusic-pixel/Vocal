#include "vocalcore/dsp/KWeighting.h"

#include <cmath>
#include <numbers>

namespace vc::dsp
{
// Coefficient derivation as in libebur128 / BS.1770-4 Annex 1.
BiquadCoeffs KWeighting::shelfCoeffs (double sr)
{
    const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
    const double K = std::tan (std::numbers::pi * f0 / sr);
    const double Vh = std::pow (10.0, G / 20.0);
    const double Vb = std::pow (Vh, 0.4996667741545416);
    const double a0 = 1.0 + K / Q + K * K;
    return { (Vh + Vb * K / Q + K * K) / a0,
             2.0 * (K * K - Vh) / a0,
             (Vh - Vb * K / Q + K * K) / a0,
             2.0 * (K * K - 1.0) / a0,
             (1.0 - K / Q + K * K) / a0 };
}

BiquadCoeffs KWeighting::highPassCoeffs (double sr)
{
    const double f0 = 38.13547087602444, Q = 0.5003270373238773;
    const double K = std::tan (std::numbers::pi * f0 / sr);
    const double a0 = 1.0 + K / Q + K * K;
    return { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
}

void KWeighting::prepare (double sr)
{
    shelf.setCoeffs (shelfCoeffs (sr));
    highPass.setCoeffs (highPassCoeffs (sr));
    reset();
}
} // namespace vc::dsp
