#include "vocalcore/ABCompare.h"

namespace vc
{
std::optional<ABCompare::Values> ABCompare::switchTo (Slot to, const Values& now)
{
    if (to == current) return std::nullopt;
    slots[int (current)] = now;
    current = to;
    auto& target = slots[int (to)];
    if (target.empty()) target = now;
    Values out = now;   // IDs the slot doesn't know keep their current value
    for (const auto& [id, v] : target)
        if (auto it = out.find (id); it != out.end()) it->second = v;
    return out;
}

void ABCompare::copyActiveToOther (const Values& now)
{
    slots[int (current)] = now;
    slots[1 - int (current)] = now;
}
} // namespace vc
