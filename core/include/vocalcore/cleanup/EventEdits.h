#pragma once

#include "vocalcore/analysis/AnalysisTypes.h"

#include <cstdint>

namespace vc
{
/** What the user chose for one detected event. */
enum class EventAction : std::uint8_t
{
    Auto = 0,     // follow the global knobs (clicks: only if strong enough for the sensitivity)
    Bypass = 1,   // leave this event untouched
    Force = 2     // always process (clicks: repair even if below the sensitivity threshold)
};

/** A per-event edit. It is anchored to the event span it was made on and
    re-attached to the detected event of the same type that overlaps it most,
    so it survives re-analysis that moves boundaries by a few samples. */
struct EventOverride
{
    EventType type = EventType::Breath;
    std::int64_t start = 0;
    std::int64_t end = 0;
    EventAction action = EventAction::Auto;
    float amountPercent = 100.0f;   // scales the global amount for this event (0-200)

    bool operator== (const EventOverride&) const = default;
};
} // namespace vc
