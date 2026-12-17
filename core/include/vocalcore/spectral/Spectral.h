#pragma once

#include "vocalcore/AudioBuffer.h"
#include "vocalcore/spectral/SpectralEdits.h"

#include <functional>
#include <span>
#include <utility>
#include <vector>

/** Spectral editor (M5): STFT grid, selection rasterising, repair and the
    spectrogram shown in the editor. */
namespace vc::spectral
{
/** The STFT grid of a take. Frame f is centred on sample f * hop. */
struct Grid
{
    int fftSize = 2048;
    int hop = 512;
    double sampleRate = 48000.0;

    int numBins() const noexcept { return fftSize / 2 + 1; }
    double binHz (double bin) const noexcept { return bin * sampleRate / fftSize; }
    double hzToBin (double hz) const noexcept { return hz * fftSize / sampleRate; }
    std::int64_t frameCentre (std::int64_t f) const noexcept { return f * hop; }
    std::int64_t numFrames (std::int64_t numSamples) const noexcept { return numSamples / hop + 1; }
};

/** About 43 ms frames at any rate: 2048 at 44.1/48 kHz, 4096 at 88.2/96 kHz. */
Grid gridFor (double sampleRate);

/** A point of a selection outline: time in samples, frequency in Hz. */
struct TFPoint
{
    double sample = 0;
    double hz = 0;
};

/** Cells whose centre lies inside the closed polygon. Frequency is treated
    on a log axis (as drawn), time linearly. */
std::vector<SpectralSpan> cellsFromPolygon (const std::vector<TFPoint>& outline, const Grid& grid, std::int64_t numSamples);

/** Cells covered by a round brush moved along `stroke`. Radius is given in
    samples (time) and octaves (frequency), i.e. a circle on screen. */
std::vector<SpectralSpan> cellsFromBrush (const std::vector<TFPoint>& stroke, double radiusSamples, double radiusOctaves,
                                          const Grid& grid, std::int64_t numSamples);

/** Set operations on sorted, non-overlapping span lists. */
std::vector<SpectralSpan> unite (const std::vector<SpectralSpan>& a, const std::vector<SpectralSpan>& b);
std::vector<SpectralSpan> subtract (const std::vector<SpectralSpan>& a, const std::vector<SpectralSpan>& b);
bool containsCell (const std::vector<SpectralSpan>& cells, std::int32_t frame, int bin) noexcept;

/** Removes `erase` from every edit and drops edits that become empty. */
void eraseCells (std::vector<SpectralEdit>& edits, const std::vector<SpectralSpan>& erase);

/** Applies the edits to the audio in place. Only frames with selected cells
    contribute: the difference they make is added back by overlap-add, so all
    samples outside those frames are bit-identical. Returns false if cancelled. */
bool apply (AudioBuffer& audio, const std::vector<SpectralEdit>& edits, const std::function<bool()>& cancel = {});

/** Display spectrogram: `rows` log-spaced bands from minHz to Nyquist, one
    column per grid frame, level quantised to 0-255 over [-100, 0] dBFS. */
struct Spectrogram
{
    Grid grid;
    int rows = 0;
    double minHz = 40.0;
    std::int64_t numFrames = 0;
    std::vector<std::uint8_t> levels;   // frame-major: levels[frame * rows + row], row 0 = lowest

    double rowToHz (double row) const noexcept;
    double hzToRow (double hz) const noexcept;
    std::uint8_t at (std::int64_t frame, int row) const noexcept { return levels[std::size_t (frame * rows + row)]; }

    static constexpr float kFloorDb = -100.0f;
};

Spectrogram computeSpectrogram (const AudioBuffer& audio, int rows = 256, double minHz = 40.0,
                                const std::function<bool()>& cancel = {});
} // namespace vc::spectral
