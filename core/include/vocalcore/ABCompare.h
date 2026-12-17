#pragma once

#include <map>
#include <optional>
#include <string>

/** A/B comparison of two complete settings (M8). Values are keyed by
    parameter ID, so a slot saved by an older version still loads: IDs it
    doesn't know keep their current value, unknown IDs are ignored. */
namespace vc
{
class ABCompare
{
public:
    using Values = std::map<std::string, float>;
    enum class Slot { A = 0, B = 1 };

    Slot active() const noexcept { return current; }

    /** Stores `now` in the active slot and makes `to` active. Returns the
        values to load, or nothing if `to` is already active. The first time
        a slot is used it starts as a copy of the other. */
    std::optional<Values> switchTo (Slot to, const Values& now);

    /** The active settings become the other slot's too. */
    void copyActiveToOther (const Values& now);

    const Values& stored (Slot s) const noexcept { return slots[int (s)]; }
    void setStored (Slot s, Values v) { slots[int (s)] = std::move (v); }
    void setActive (Slot s) noexcept { current = s; }

private:
    Values slots[2];
    Slot current = Slot::A;
};
} // namespace vc
