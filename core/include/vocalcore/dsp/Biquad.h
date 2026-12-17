#pragma once

#include <cmath>
#include <numbers>

namespace vc::dsp
{
struct BiquadCoeffs
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;   // a0 normalised to 1

    /** RBJ cookbook designs. */
    static BiquadCoeffs lowPass (double sr, double f, double q = std::numbers::sqrt2 / 2) { return rbj (0, sr, f, q, 0); }
    static BiquadCoeffs highPass (double sr, double f, double q = std::numbers::sqrt2 / 2) { return rbj (1, sr, f, q, 0); }
    static BiquadCoeffs bandPass (double sr, double f, double q) { return rbj (2, sr, f, q, 0); }
    static BiquadCoeffs peak (double sr, double f, double q, double gainDb) { return rbj (3, sr, f, q, gainDb); }
    static BiquadCoeffs highShelf (double sr, double f, double q, double gainDb) { return rbj (4, sr, f, q, gainDb); }

    /** Magnitude response at frequency f (for tests and UI). */
    double magnitudeAt (double sr, double f) const
    {
        const double w = 2.0 * std::numbers::pi * f / sr;
        const double cr1 = std::cos (w), ci1 = -std::sin (w), cr2 = std::cos (2 * w), ci2 = -std::sin (2 * w);
        const double nr = b0 + b1 * cr1 + b2 * cr2, ni = b1 * ci1 + b2 * ci2;
        const double dr = 1 + a1 * cr1 + a2 * cr2,  di = a1 * ci1 + a2 * ci2;
        return std::sqrt ((nr * nr + ni * ni) / (dr * dr + di * di));
    }

private:
    static BiquadCoeffs rbj (int type, double sr, double f, double q, double gainDb)
    {
        const double w0 = 2.0 * std::numbers::pi * f / sr;
        const double cw = std::cos (w0), sw = std::sin (w0);
        const double alpha = sw / (2.0 * q);
        const double A = std::pow (10.0, gainDb / 40.0);
        double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

        switch (type)
        {
            case 0: b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = b0; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
            case 1: b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = b0; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
            case 2: b0 = alpha; b1 = 0; b2 = -alpha; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; break;
            case 3: b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A; a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A; break;
            default:
            {
                const double sA = 2 * std::sqrt (A) * alpha;
                b0 = A * ((A + 1) + (A - 1) * cw + sA);
                b1 = -2 * A * ((A - 1) + (A + 1) * cw);
                b2 = A * ((A + 1) + (A - 1) * cw - sA);
                a0 = (A + 1) - (A - 1) * cw + sA;
                a1 = 2 * ((A - 1) - (A + 1) * cw);
                a2 = (A + 1) - (A - 1) * cw - sA;
            }
        }
        return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    }
};

/** Transposed direct form II biquad (double state for low-frequency accuracy). */
class Biquad
{
public:
    Biquad() = default;
    explicit Biquad (const BiquadCoeffs& c) : k (c) {}

    void setCoeffs (const BiquadCoeffs& c) noexcept { k = c; }
    void reset() noexcept { z1 = z2 = 0; }

    float process (float xin) noexcept
    {
        const double x = xin;
        const double y = k.b0 * x + z1;
        z1 = k.b1 * x - k.a1 * y + z2;
        z2 = k.b2 * x - k.a2 * y;
        return static_cast<float> (y);
    }

    void process (float* data, std::size_t n) noexcept
    {
        for (std::size_t i = 0; i < n; ++i) data[i] = process (data[i]);
    }

    const BiquadCoeffs& coeffs() const noexcept { return k; }

private:
    BiquadCoeffs k;
    double z1 = 0, z2 = 0;
};
} // namespace vc::dsp
