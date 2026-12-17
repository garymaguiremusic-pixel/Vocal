#include "vocalcore/dsp/LPC.h"

#include <cmath>

namespace vc::dsp
{
std::vector<double> lpcCoefficients (const float* x, std::size_t n, int order)
{
    std::vector<double> r ((std::size_t) order + 1, 0.0);
    for (int lag = 0; lag <= order; ++lag)
    {
        double s = 0;
        for (std::size_t i = (std::size_t) lag; i < n; ++i)
            s += (double) x[i] * (double) x[i - (std::size_t) lag];
        r[(std::size_t) lag] = s;
    }

    std::vector<double> a ((std::size_t) order + 1, 0.0);
    a[0] = 1.0;
    if (r[0] <= 1e-12)
        return a;

    r[0] *= 1.0 + 1e-9;   // white-noise correction for stability
    double err = r[0];
    std::vector<double> tmp (a.size());

    for (int i = 1; i <= order; ++i)
    {
        double acc = r[(std::size_t) i];
        for (int j = 1; j < i; ++j)
            acc += a[(std::size_t) j] * r[(std::size_t) (i - j)];
        const double k = -acc / err;

        tmp = a;
        for (int j = 1; j < i; ++j)
            a[(std::size_t) j] = tmp[(std::size_t) j] + k * tmp[(std::size_t) (i - j)];
        a[(std::size_t) i] = k;

        err *= (1.0 - k * k);
        if (err <= 1e-12) break;
    }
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
