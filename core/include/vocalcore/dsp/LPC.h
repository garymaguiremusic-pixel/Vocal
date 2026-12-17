#pragma once

#include <cstddef>
#include <vector>

namespace vc::dsp
{
/** Linear prediction via autocorrelation + Levinson-Durbin.
    coeffs[0] = 1, prediction error e[n] = sum_k coeffs[k] * x[n-k]. */
std::vector<double> lpcCoefficients (const float* x, std::size_t n, int order);

/** Same as lpcCoefficients without allocating: a, r and tmp each hold at
    least order + 1 values; a receives the coefficients. Real-time safe. */
void lpcCoefficientsInto (const float* x, std::size_t n, int order, double* a, double* r, double* tmp) noexcept;

/** Residual (prediction error) of x using the given coefficients.
    Samples before x[0] are treated as zero. */
void lpcResidual (const float* x, std::size_t n, const std::vector<double>& coeffs, float* out);
} // namespace vc::dsp
