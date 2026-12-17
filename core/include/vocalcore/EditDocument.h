#pragma once

#include "cleanup/EventEdits.h"
#include "level/GainCurve.h"
#include "spectral/SpectralEdits.h"
#include "restore/Restoration.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace vc
{
/** Leveler settings (same units as the plug-in knobs). */
struct LevelerSettings
{
    float targetLufs = -18.0f;
    float rangeDb = 12.0f;          // maximum boost/cut
    float speedPercent = 50.0f;     // 0 = slow phrase-level, 100 = fast syllable-level
    float preservePercent = 30.0f;  // keeps this much of the original dynamics
    bool enabled = true;

    bool operator== (const LevelerSettings&) const = default;
};

/** Clean-up settings (same units as the plug-in knobs). */
struct CleanupSettings
{
    float breathGainDb = -10.0f;
    float sibilanceGainDb = -4.0f;
    float plosivePercent = 80.0f;
    float clickInWordsPercent = 40.0f;
    float clickBetweenPercent = 70.0f;
    float outputGainDb = 0.0f;

    bool operator== (const CleanupSettings&) const = default;
};

/** The complete, non-destructive edit state of one take (one ARA audio
    modification). The original audio is never changed: rendering applies
    this document to it. Saved in the ARA archive. */
struct EditDocument
{
    LevelerSettings leveler;
    CleanupSettings cleanup;
    RestoreSettings restore;                    // de-reverb and isolation
    std::vector<CurveOverride> gainOverrides;   // drawn and locked gain, non-overlapping, sorted
    std::vector<EventOverride> eventOverrides;  // per-event bypass/force/amount
    std::vector<SpectralEdit> spectralEdits;    // spectral editor selections, in drawing order

    bool operator== (const EditDocument&) const = default;

    std::vector<std::uint8_t> serialize() const;
    static std::optional<EditDocument> deserialize (std::span<const std::uint8_t> bytes);
};
} // namespace vc
