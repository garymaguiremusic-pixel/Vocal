#include "vocalcore/spectral/Spectral.h"
#include "vocalcore/dsp/FFT.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>

namespace vc::spectral
{
namespace
{
    constexpr double kPi = std::numbers::pi;

    double hannAt (double n, double N) { return (n < 0 || n >= N) ? 0.0 : 0.5 - 0.5 * std::cos (2.0 * kPi * n / N); }

    /** Bins whose centre frequency lies in [loHz, hiHz]; bin 0 counts as half a bin. */
    std::pair<int, int> binsBetween (double loHz, double hiHz, const Grid& g)
    {
        const double binW = g.sampleRate / g.fftSize;
        auto centre = [binW] (int b) { return std::max (0.5, double (b)) * binW; };
        int b0 = std::max (0, int (std::ceil (loHz / binW)));
        if (b0 > 0 && centre (b0 - 1) >= loHz) --b0;   // bin 0 sits at half a bin
        int b1 = std::min (g.numBins(), int (std::floor (hiHz / binW)) + 1);
        while (b0 < b1 && centre (b0) < loHz) ++b0;
        return { b0, std::max (b0, b1) };
    }

    std::vector<SpectralSpan> normalise (std::vector<SpectralSpan> s)
    {
        s.erase (std::remove_if (s.begin(), s.end(), [] (const SpectralSpan& x) { return x.bin1 <= x.bin0; }), s.end());
        std::sort (s.begin(), s.end(), [] (const SpectralSpan& a, const SpectralSpan& b)
                   { return a.frame != b.frame ? a.frame < b.frame : a.bin0 < b.bin0; });
        std::vector<SpectralSpan> out;
        for (const auto& x : s)
        {
            if (! out.empty() && out.back().frame == x.frame && x.bin0 <= out.back().bin1)
                out.back().bin1 = std::max (out.back().bin1, x.bin1);
            else
                out.push_back (x);
        }
        return out;
    }

    void addSpan (std::vector<SpectralSpan>& out, std::int64_t f, std::pair<int, int> bins)
    {
        if (bins.second > bins.first)
            out.push_back ({ std::int32_t (f), std::uint16_t (bins.first), std::uint16_t (bins.second) });
    }

    /** Equal-range of spans in one frame. */
    auto frameRange (const std::vector<SpectralSpan>& cells, std::int32_t frame)
    {
        return std::equal_range (cells.begin(), cells.end(), SpectralSpan { frame, 0, 0 },
                                 [] (const SpectralSpan& a, const SpectralSpan& b) { return a.frame < b.frame; });
    }

    /** Sliding cache of magnitude spectra for one channel. */
    class MagnitudeCache
    {
    public:
        MagnitudeCache (const std::vector<float>& x, const Grid& g, const std::vector<float>& window, const dsp::FFT& fft)
            : signal (x), grid (g), win (window), fftRef (fft), scratch (static_cast<std::size_t> (g.fftSize)),
              slots (kSlots), ids (kSlots, std::numeric_limits<std::int64_t>::min())
        {
            for (auto& s : slots) s.resize (std::size_t (g.numBins()));
        }

        /** Complex spectrum of frame f into out (fftSize values). */
        void spectrum (std::int64_t f, std::complex<float>* out) const
        {
            const auto N = std::int64_t (grid.fftSize);
            const auto start = f * grid.hop - N / 2;
            const auto n = std::int64_t (signal.size());
            for (std::int64_t i = 0; i < N; ++i)
            {
                const auto t = start + i;
                out[i] = { (t >= 0 && t < n) ? signal[std::size_t (t)] * win[std::size_t (i)] : 0.0f, 0.0f };
            }
            fftRef.forward (out);
        }

        const std::vector<float>& magnitude (std::int64_t f)
        {
            const auto slot = std::size_t (((f % kSlots) + kSlots) % kSlots);
            if (ids[slot] != f)
            {
                spectrum (f, scratch.data());
                for (std::size_t b = 0; b < slots[slot].size(); ++b) slots[slot][b] = std::abs (scratch[b]);
                ids[slot] = f;
            }
            return slots[slot];
        }

        static constexpr std::int64_t kSlots = 96;

    private:
        const std::vector<float>& signal;
        const Grid& grid;
        const std::vector<float>& win;
        const dsp::FFT& fftRef;
        mutable std::vector<std::complex<float>> scratch;
        std::vector<std::vector<float>> slots;
        std::vector<std::int64_t> ids;
    };

    constexpr int kInterpolateReach = 32;   // frames searched on each side (~340 ms)
} // namespace

//==============================================================================
Grid gridFor (double sampleRate)
{
    Grid g;
    g.sampleRate = sampleRate;
    g.fftSize = int (dsp::FFT::nextPowerOfTwo (std::size_t (std::max (256.0, sampleRate * 0.0425))));
    g.hop = g.fftSize / 4;
    return g;
}

std::vector<SpectralSpan> cellsFromPolygon (const std::vector<TFPoint>& outline, const Grid& grid, std::int64_t numSamples)
{
    if (outline.size() < 3) return {};
    const double minLogHz = std::log2 (grid.binHz (0.5));
    auto logHz = [minLogHz] (double hz) { return hz > 0 ? std::max (minLogHz, std::log2 (hz)) : minLogHz; };

    double s0 = outline[0].sample, s1 = s0;
    for (const auto& p : outline) { s0 = std::min (s0, p.sample); s1 = std::max (s1, p.sample); }
    const auto lastFrame = grid.numFrames (numSamples) - 1;
    const auto f0 = std::max<std::int64_t> (0, std::int64_t (std::ceil (s0 / grid.hop)));
    const auto f1 = std::min<std::int64_t> (lastFrame, std::int64_t (std::floor (s1 / grid.hop)));

    std::vector<SpectralSpan> out;
    std::vector<double> crossings;
    for (auto f = f0; f <= f1; ++f)
    {
        const double x = double (grid.frameCentre (f));
        crossings.clear();
        for (std::size_t i = 0; i < outline.size(); ++i)
        {
            const auto& a = outline[i];
            const auto& b = outline[(i + 1) % outline.size()];
            if ((a.sample <= x) == (b.sample <= x)) continue;   // half-open rule: no double counting at vertices
            const double t = (x - a.sample) / (b.sample - a.sample);
            crossings.push_back (logHz (a.hz) + t * (logHz (b.hz) - logHz (a.hz)));
        }
        std::sort (crossings.begin(), crossings.end());
        for (std::size_t i = 0; i + 1 < crossings.size(); i += 2)
            addSpan (out, f, binsBetween (std::exp2 (crossings[i]), std::exp2 (crossings[i + 1]), grid));
    }
    return normalise (std::move (out));
}

std::vector<SpectralSpan> cellsFromBrush (const std::vector<TFPoint>& stroke, double radiusSamples, double radiusOctaves,
                                          const Grid& grid, std::int64_t numSamples)
{
    if (stroke.empty() || radiusSamples <= 0 || radiusOctaves <= 0) return {};
    const double minLogHz = std::log2 (grid.binHz (0.5));
    auto logHz = [minLogHz] (double hz) { return hz > 0 ? std::max (minLogHz, std::log2 (hz)) : minLogHz; };
    const auto lastFrame = grid.numFrames (numSamples) - 1;

    // Resample the stroke so consecutive dabs overlap (step <= radius / 2).
    std::vector<std::pair<double, double>> dabs;   // (sample, log2 Hz)
    for (std::size_t i = 0; i < stroke.size(); ++i)
    {
        const std::pair<double, double> p { stroke[i].sample, logHz (stroke[i].hz) };
        if (! dabs.empty())
        {
            const auto q = dabs.back();
            const double dist = std::hypot ((p.first - q.first) / radiusSamples, (p.second - q.second) / radiusOctaves);
            const int steps = int (std::ceil (dist / 0.5));
            for (int k = 1; k < steps; ++k)
            {
                const double t = double (k) / steps;
                dabs.emplace_back (q.first + t * (p.first - q.first), q.second + t * (p.second - q.second));
            }
        }
        dabs.push_back (p);
    }

    std::vector<SpectralSpan> out;
    for (const auto& [cs, cl] : dabs)
    {
        const auto f0 = std::max<std::int64_t> (0, std::int64_t (std::ceil ((cs - radiusSamples) / grid.hop)));
        const auto f1 = std::min<std::int64_t> (lastFrame, std::int64_t (std::floor ((cs + radiusSamples) / grid.hop)));
        for (auto f = f0; f <= f1; ++f)
        {
            const double dx = (double (grid.frameCentre (f)) - cs) / radiusSamples;
            if (std::abs (dx) > 1.0) continue;
            const double h = radiusOctaves * std::sqrt (1.0 - dx * dx);
            addSpan (out, f, binsBetween (std::exp2 (cl - h), std::exp2 (cl + h), grid));
        }
    }
    return normalise (std::move (out));
}

std::vector<SpectralSpan> unite (const std::vector<SpectralSpan>& a, const std::vector<SpectralSpan>& b)
{
    std::vector<SpectralSpan> all (a);
    all.insert (all.end(), b.begin(), b.end());
    return normalise (std::move (all));
}

std::vector<SpectralSpan> subtract (const std::vector<SpectralSpan>& a, const std::vector<SpectralSpan>& bIn)
{
    const auto b = normalise (bIn);
    std::vector<SpectralSpan> out;
    for (const auto& s : a)
    {
        int lo = s.bin0;
        const int hi = s.bin1;
        const auto [first, last] = frameRange (b, s.frame);
        for (auto it = first; it != last && lo < hi; ++it)
        {
            if (it->bin1 <= lo || it->bin0 >= hi) continue;
            if (it->bin0 > lo) out.push_back ({ s.frame, std::uint16_t (lo), it->bin0 });
            lo = std::max (lo, int (it->bin1));
        }
        if (lo < hi) out.push_back ({ s.frame, std::uint16_t (lo), std::uint16_t (hi) });
    }
    return out;
}

bool containsCell (const std::vector<SpectralSpan>& cells, std::int32_t frame, int bin) noexcept
{
    const auto [first, last] = frameRange (cells, frame);
    for (auto it = first; it != last; ++it)
        if (bin >= it->bin0 && bin < it->bin1) return true;
    return false;
}

void eraseCells (std::vector<SpectralEdit>& edits, const std::vector<SpectralSpan>& erase)
{
    for (auto& e : edits) e.cells = subtract (e.cells, erase);
    edits.erase (std::remove_if (edits.begin(), edits.end(), [] (const SpectralEdit& e) { return e.cells.empty(); }), edits.end());
}

//==============================================================================
bool apply (AudioBuffer& audio, const std::vector<SpectralEdit>& edits, const std::function<bool()>& cancel)
{
    const auto n = std::int64_t (audio.numSamples());
    if (n == 0 || edits.empty()) return true;

    const auto grid = gridFor (audio.sampleRate);
    std::vector<const SpectralEdit*> active;
    std::vector<SpectralSpan> anySelected;
    for (const auto& e : edits)
        if (int (e.fftSize) == grid.fftSize && ! e.cells.empty())
        {
            active.push_back (&e);
            anySelected = unite (anySelected, e.cells);
        }
    if (active.empty()) return true;

    // Frames to process, ascending.
    std::vector<std::int32_t> frames;
    for (const auto& s : anySelected)
        if (frames.empty() || frames.back() != s.frame) frames.push_back (s.frame);

    const int N = grid.fftSize, bins = grid.numBins();
    const auto lastFrame = grid.numFrames (n) - 1;
    std::vector<float> win (static_cast<std::size_t> (N));
    for (int i = 0; i < N; ++i) win[std::size_t (i)] = float (std::sqrt (hannAt (i, N)));   // sqrt-Hann analysis and synthesis
    const dsp::FFT fft (static_cast<std::size_t> (N));

    std::vector<std::complex<float>> X (static_cast<std::size_t> (N));
    std::vector<float> gain (static_cast<std::size_t> (bins)), smoothed (static_cast<std::size_t> (bins));

    for (auto& ch : audio.channels)
    {
        MagnitudeCache mags (ch, grid, win, fft);
        std::vector<float> delta;   // for the current run of frames
        std::int64_t deltaStart = 0;

        auto flush = [&]
        {
            for (std::size_t i = 0; i < delta.size(); ++i)
            {
                const auto t = deltaStart + std::int64_t (i);
                if (t < 0 || t >= n) continue;
                // Window-sum normalisation (exact at the take's edges as well).
                double norm = 0;
                const auto fa = std::max<std::int64_t> (0, (t - N / 2) / grid.hop - 1);
                const auto fb = std::min<std::int64_t> (lastFrame, (t + N / 2) / grid.hop + 1);
                for (auto f = fa; f <= fb; ++f) norm += hannAt (double (t - (f * grid.hop - N / 2)), N);
                if (norm > 1e-6) ch[std::size_t (t)] += float (delta[i] / norm);
            }
            delta.clear();
        };

        for (const auto f : frames)
        {
            if (cancel && cancel()) return false;

            // Per-bin gain from every edit covering this frame.
            std::fill (gain.begin(), gain.end(), 1.0f);
            const auto& mag = mags.magnitude (f);
            const std::vector<float> here (mag);   // copy: cache slots move as neighbours load

            for (const auto* e : active)
            {
                const auto [first, last] = frameRange (e->cells, f);
                for (auto it = first; it != last; ++it)
                    for (int b = it->bin0; b < std::min (int (it->bin1), bins); ++b)
                    {
                        float g = 1.0f;
                        if (e->action == SpectralAction::Attenuate)
                            g = std::pow (10.0f, std::min (0.0f, e->gainDb) / 20.0f);
                        else
                        {
                            // Nearest unselected frames in this bin on each side.
                            float left = -1, right = -1;
                            int dl = 0, dr = 0;
                            for (int d = 1; d <= kInterpolateReach && left < 0; ++d)
                                if (f - d >= 0 && ! containsCell (anySelected, f - d, b)) { left = mags.magnitude (f - d)[std::size_t (b)]; dl = d; }
                            for (int d = 1; d <= kInterpolateReach && right < 0; ++d)
                                if (f + d <= lastFrame && ! containsCell (anySelected, std::int32_t (f + d), b)) { right = mags.magnitude (f + d)[std::size_t (b)]; dr = d; }
                            float target;
                            if (left >= 0 && right >= 0)
                            {
                                const float t = float (dl) / float (dl + dr);
                                target = std::exp ((1 - t) * std::log (left + 1e-12f) + t * std::log (right + 1e-12f));
                            }
                            else if (left >= 0) target = left;
                            else if (right >= 0) target = right;
                            else target = here[std::size_t (b)];   // nothing to interpolate from
                            g = std::min (1.0f, target / (here[std::size_t (b)] + 1e-12f));
                        }
                        gain[std::size_t (b)] = std::min (gain[std::size_t (b)], g);
                    }
            }

            // Soften the selection's frequency edges by one bin.
            for (int b = 0; b < bins; ++b)
            {
                const float l = gain[std::size_t (std::max (0, b - 1))], r = gain[std::size_t (std::min (bins - 1, b + 1))];
                smoothed[std::size_t (b)] = 0.25f * l + 0.5f * gain[std::size_t (b)] + 0.25f * r;
            }

            // Difference spectrum X * (G - 1), back to time, windowed, overlap-added.
            mags.spectrum (f, X.data());
            for (int b = 0; b < bins; ++b)
            {
                const float d = smoothed[std::size_t (b)] - 1.0f;
                X[std::size_t (b)] *= d;
                if (b > 0 && b < N / 2) X[std::size_t (N - b)] = std::conj (X[std::size_t (b)]);
            }
            fft.inverse (X.data());

            const auto start = std::int64_t (f) * grid.hop - N / 2;
            if (! delta.empty() && start > deltaStart + std::int64_t (delta.size())) flush();
            if (delta.empty()) deltaStart = start;
            const auto need = std::size_t (start - deltaStart + N);
            if (delta.size() < need) delta.resize (need, 0.0f);
            for (int i = 0; i < N; ++i)
                delta[std::size_t (start - deltaStart + i)] += X[std::size_t (i)].real() * win[std::size_t (i)];
        }
        flush();
    }
    return true;
}

//==============================================================================
double Spectrogram::rowToHz (double row) const noexcept
{
    const double nyq = grid.sampleRate * 0.5;
    return minHz * std::pow (nyq / minHz, row / rows);
}

double Spectrogram::hzToRow (double hz) const noexcept
{
    const double nyq = grid.sampleRate * 0.5;
    return rows * std::log (std::max (hz, 1e-3) / minHz) / std::log (nyq / minHz);
}

Spectrogram computeSpectrogram (const AudioBuffer& audio, int rows, double minHz, const std::function<bool()>& cancel)
{
    Spectrogram s;
    s.grid = gridFor (audio.sampleRate);
    s.rows = rows;
    s.minHz = minHz;
    const auto mono = audio.mixToMono();
    const auto n = std::int64_t (mono.size());
    if (n == 0) return s;

    s.numFrames = s.grid.numFrames (n);
    s.levels.assign (std::size_t (s.numFrames * rows), 0);

    const int N = s.grid.fftSize, bins = s.grid.numBins();
    const dsp::FFT fft (static_cast<std::size_t> (N));
    std::vector<float> frame (static_cast<std::size_t> (N)), power (static_cast<std::size_t> (bins)), win (static_cast<std::size_t> (N));
    std::vector<std::complex<float>> scratch (static_cast<std::size_t> (N));
    for (int i = 0; i < N; ++i) win[std::size_t (i)] = float (hannAt (i, N));
    const double ref = 20.0 * std::log10 (N / 4.0);   // full-scale sine -> 0 dB

    // Bin range of each row (at least the nearest bin).
    std::vector<std::pair<int, int>> rowBins (static_cast<std::size_t> (rows));
    for (int r = 0; r < rows; ++r)
    {
        const double lo = s.grid.hzToBin (s.rowToHz (r)), hi = s.grid.hzToBin (s.rowToHz (r + 1));
        int b0 = int (std::round (lo)), b1 = int (std::round (hi));
        b0 = std::clamp (b0, 0, bins - 1);
        b1 = std::clamp (std::max (b1, b0 + 1), b0 + 1, bins);
        rowBins[std::size_t (r)] = { b0, b1 };
    }

    for (std::int64_t f = 0; f < s.numFrames; ++f)
    {
        if ((f & 255) == 0 && cancel && cancel()) return {};
        const auto start = f * s.grid.hop - N / 2;
        for (int i = 0; i < N; ++i)
        {
            const auto t = start + i;
            frame[std::size_t (i)] = (t >= 0 && t < n) ? mono[std::size_t (t)] * win[std::size_t (i)] : 0.0f;
        }
        fft.powerSpectrum (frame.data(), frame.size(), scratch.data(), power.data());
        for (int r = 0; r < rows; ++r)
        {
            float p = 0;
            for (int b = rowBins[std::size_t (r)].first; b < rowBins[std::size_t (r)].second; ++b) p = std::max (p, power[std::size_t (b)]);
            const double db = 10.0 * std::log10 (double (p) + 1e-30) - ref;
            const double v = (db - Spectrogram::kFloorDb) / -Spectrogram::kFloorDb * 255.0;
            s.levels[std::size_t (f * rows + r)] = std::uint8_t (std::clamp (v, 0.0, 255.0));
        }
    }
    return s;
}
} // namespace vc::spectral
