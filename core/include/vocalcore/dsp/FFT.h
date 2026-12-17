#pragma once

#include <complex>
#include <cstddef>
#include <vector>

namespace vc::dsp
{
/** In-place iterative radix-2 complex FFT. Size must be a power of two.
    Twiddles and bit-reversal tables are built once in the constructor, so
    perform() does not allocate. */
class FFT
{
public:
    explicit FFT (std::size_t size);

    std::size_t size() const noexcept { return n; }

    void forward (std::complex<float>* data) const noexcept { perform (data, false); }
    /** Inverse transform, scaled by 1/N. */
    void inverse (std::complex<float>* data) const noexcept { perform (data, true); }

    /** |X[k]|^2 for k = 0..N/2 of a real frame (zero-padded if shorter than N).
        scratch must hold N values. */
    void powerSpectrum (const float* frame, std::size_t frameLen,
                        std::complex<float>* scratch, float* powerOut) const noexcept;

    static std::size_t nextPowerOfTwo (std::size_t v) noexcept
    {
        std::size_t p = 1;
        while (p < v) p <<= 1;
        return p;
    }

private:
    void perform (std::complex<float>* data, bool inverse) const noexcept;

    std::size_t n;
    std::vector<std::complex<float>> twiddles;
    std::vector<std::size_t> bitrev;
};
} // namespace vc::dsp
