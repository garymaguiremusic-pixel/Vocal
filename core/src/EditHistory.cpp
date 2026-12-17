#include "vocalcore/EditHistory.h"

#include <algorithm>

namespace vc
{
bool EditHistory::record (EditStep step)
{
    std::erase_if (step.changes, [] (const EditChange& c) { return c.before == c.after; });

    // Merge into the open gesture: same key, soon enough, nothing undone since.
    if (gestureOpen && step.mergeKey != 0 && position == steps.size() && position > 0)
    {
        auto& top = steps.back();
        if (top.mergeKey == step.mergeKey && step.time - top.time <= mergeWindow)
        {
            for (auto& c : step.changes)
            {
                auto it = std::find_if (top.changes.begin(), top.changes.end(), [&] (const EditChange& t) { return t.takeId == c.takeId; });
                if (it != top.changes.end()) it->after = std::move (c.after);
                else top.changes.push_back (std::move (c));
            }
            std::erase_if (top.changes, [] (const EditChange& c) { return c.before == c.after; });
            top.time = step.time;
            if (top.changes.empty())   // the gesture came back to where it started
            {
                steps.pop_back();
                --position;
                gestureOpen = false;
            }
            return true;
        }
    }

    if (step.changes.empty())
        return false;

    steps.erase (steps.begin() + std::ptrdiff_t (position), steps.end());
    steps.push_back (std::move (step));
    if (steps.size() > limit)
        steps.erase (steps.begin(), steps.begin() + std::ptrdiff_t (steps.size() - limit));
    position = steps.size();
    gestureOpen = true;
    return true;
}

const EditStep* EditHistory::undo()
{
    if (! canUndo()) return nullptr;
    gestureOpen = false;
    return &steps[--position];
}

const EditStep* EditHistory::redo()
{
    if (! canRedo()) return nullptr;
    gestureOpen = false;
    return &steps[position++];
}

std::vector<std::pair<std::uint64_t, EditDocument>> EditHistory::jumpTo (std::size_t target)
{
    target = std::min (target, steps.size());
    std::vector<std::pair<std::uint64_t, EditDocument>> out;
    while (position > target)
        for (const auto& c : undo()->changes) out.emplace_back (c.takeId, c.before);
    while (position < target)
        for (const auto& c : redo()->changes) out.emplace_back (c.takeId, c.after);
    return out;
}

void EditHistory::forgetTake (std::uint64_t takeId)
{
    std::size_t newPosition = position;
    for (std::size_t i = steps.size(); i-- > 0;)
    {
        std::erase_if (steps[i].changes, [takeId] (const EditChange& c) { return c.takeId == takeId; });
        if (steps[i].changes.empty())
        {
            steps.erase (steps.begin() + std::ptrdiff_t (i));
            if (i < newPosition) --newPosition;
        }
    }
    position = newPosition;
    gestureOpen = false;
}
} // namespace vc
