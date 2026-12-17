#include "vocalcore/dsp/LPC.h"

#include <cmath>

namespace vc::dsp
{
void lpcCoefficientsInto (const float* x, std::size_t n, int order, double* a, double* r, double* tmp) noexcept
{
    const auto len = std::size_t (order) + 1;
    for (int lag = 0; lag <= order; ++lag)
    {
        double s = 0;
        for (std::size_t i = (std::size_t) lag; i < n; ++i)
            s += (double) x[i] * (double) x[i - (std::size_t) lag];
        r[lag] = s;
    }

    for (std::size_t i = 0; i < len; ++i) a[i] = 0.0;
    a[0] = 1.0;
    if (r[0] <= 1e-12)
        return;

    r[0] *= 1.0 + 1e-9;   // white-noise correction for stability
    double err = r[0];

    for (int i = 1; i <= order; ++i)
    {
        double acc = r[i];
        for (int j = 1; j < i; ++j)
            acc += a[j] * r[i - j];
        const double k = -acc / err;

        for (std::size_t j = 0; j < len; ++j) tmp[j] = a[j];
        for (int j = 1; j < i; ++j)
            a[j] = tmp[j] + k * tmp[i - j];
        a[i] = k;

        err *= (1.0 - k * k);
        if (err <= 1e-12) break;
    }
}

std::vector<double> lpcCoefficients (const float* x, std::size_t n, int order)
{
    const auto len = std::size_t (order) + 1;
    std::vector<double> a (len), r (len), tmp (len);
    lpcCoefficientsInto (x, n, order, a.data(), r.data(), tmp.data());
    return a;
}

void lpcResidual (const float* x, std::size_t n, const std::vector<double>& c, float* out)
{
    const std::size_t order = c.size() - 1;
    for (std::size_t i = 0; i < n; ++i)
    {
        double e = x[i];
        for (std::size_t k = 1; k <= order && k <= i; ++k)
            e += c[k] * x[i - k];
        out[i] = (float) e;
    }
}
} // namespace vc::dsp
