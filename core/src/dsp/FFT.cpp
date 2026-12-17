#include "vocalcore/dsp/FFT.h"

#include <cassert>
#include <cmath>
#include <numbers>

namespace vc::dsp
{
FFT::FFT (std::size_t size) : n (size), twiddles (size / 2), bitrev (size)
{
    assert (size >= 2 && (size & (size - 1)) == 0);

    for (std::size_t k = 0; k < n / 2; ++k)
    {
        const double a = -2.0 * std::numbers::pi * static_cast<double> (k) / static_cast<double> (n);
        twiddles[k] = { static_cast<float> (std::cos (a)), static_cast<float> (std::sin (a)) };
    }

    std::size_t bits = 0;
    while ((std::size_t (1) << bits) < n) ++bits;
    for (std::size_t i = 0; i < n; ++i)
    {
        std::size_t r = 0;
        for (std::size_t b = 0; b < bits; ++b)
            if (i & (std::size_t (1) << b)) r |= std::size_t (1) << (bits - 1 - b);
        bitrev[i] = r;
    }
}

void FFT::perform (std::complex<float>* data, bool inverse) const noexcept
{
    for (std::size_t i = 0; i < n; ++i)
        if (i < bitrev[i]) std::swap (data[i], data[bitrev[i]]);

    for (std::size_t len = 2; len <= n; len <<= 1)
    {
        const std::size_t half = len / 2, step = n / len;
        for (std::size_t start = 0; start < n; start += len)
            for (std::size_t k = 0; k < half; ++k)
            {
                auto w = twiddles[k * step];
                if (inverse) w = std::conj (w);
                const auto t = w * data[start + k + half];
                data[start + k + half] = data[start + k] - t;
                data[start + k] += t;
            }
    }

    if (inverse)
    {
        const float s = 1.0f / static_cast<float> (n);
        for (std::size_t i = 0; i < n; ++i) data[i] *= s;
    }
}

void FFT::powerSpectrum (const float* frame, std::size_t frameLen,
                         std::complex<float>* scratch, float* powerOut) const noexcept
{
    for (std::size_t i = 0; i < n; ++i)
        scratch[i] = { i < frameLen ? frame[i] : 0.0f, 0.0f };
    forward (scratch);
    for (std::size_t k = 0; k <= n / 2; ++k)
        powerOut[k] = std::norm (scratch[k]);
}
} // namespace vc::dsp
