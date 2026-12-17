#pragma once

#include <cstdint>
#include <vector>

namespace vc
{
/** What a spectral selection does. */
enum class SpectralAction : std::uint8_t
{
    Attenuate = 0,    // fixed gain inside the selection
    Interpolate = 1   // magnitude rebuilt from the unselected frames on either side (only ever lowers)
};

/** A run of STFT bins [bin0, bin1) in one frame. */
struct SpectralSpan
{
    std::int32_t frame = 0;
    std::uint16_t bin0 = 0;
    std::uint16_t bin1 = 0;

    bool operator== (const SpectralSpan&) const = default;
};

/** One selection made in the spectral editor. Cells live on the STFT grid
    with `fftSize` (hop = fftSize / 4); a take at another rate ignores it. */
struct SpectralEdit
{
    SpectralAction action = SpectralAction::Attenuate;
    float gainDb = -24.0f;                 // Attenuate only
    std::uint32_t fftSize = 2048;
    std::vector<SpectralSpan> cells;       // sorted by frame, then bin0; non-overlapping

    bool operator== (const SpectralEdit&) const = default;
};
} // namespace vc
