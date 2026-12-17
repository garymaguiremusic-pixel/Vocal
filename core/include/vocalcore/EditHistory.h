#pragma once

#include "vocalcore/EditDocument.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

/** Undo history for take edits (M8).

    One step is one user action, and may touch several takes (a knob move
    applies to every selected take). Each change keeps the whole edit
    document before and after, so undo and redo are exact and need no
    per-edit inverse logic.

    Continuous gestures (a knob drag, repeated wheel steps) arrive as many
    small steps with the same merge key; they fold into one step as long as
    they keep coming within the merge window. */
namespace vc
{
struct EditChange
{
    std::uint64_t takeId = 0;
    EditDocument before, after;
};

struct EditStep
{
    std::string label;
    std::vector<EditChange> changes;
    std::uint64_t mergeKey = 0;   // 0: never merges
    double time = 0.0;            // seconds, any monotonic clock
};

class EditHistory
{
public:
    explicit EditHistory (std::size_t maxSteps = 200, double mergeWindowSeconds = 1.0)
        : limit (maxSteps), mergeWindow (mergeWindowSeconds) {}

    /** Adds a step after the current position (dropping anything that was
        undone). Changes whose before == after are ignored; a step with no
        real change is not recorded. Returns true if recorded or merged. */
    bool record (EditStep step);

    /** Stops the next step from merging into the current one. */
    void closeGesture() noexcept { gestureOpen = false; }

    bool canUndo() const noexcept { return position > 0; }
    bool canRedo() const noexcept { return position < steps.size(); }

    /** Moves back one step and returns it: apply each change's `before`. */
    const EditStep* undo();
    /** Moves forward one step and returns it: apply each change's `after`. */
    const EditStep* redo();

    /** Label of the step undo / redo would apply, or empty. */
    std::string undoLabel() const { return canUndo() ? steps[position - 1].label : std::string(); }
    std::string redoLabel() const { return canRedo() ? steps[position].label : std::string(); }

    /** Every step in order; the first `getPosition()` are applied. */
    const std::vector<EditStep>& getSteps() const noexcept { return steps; }
    std::size_t getPosition() const noexcept { return position; }

    /** Changes needed to move from the current position to `target`
        (0..size): a list of (takeId, document) in the order to apply them. */
    std::vector<std::pair<std::uint64_t, EditDocument>> jumpTo (std::size_t target);

    /** A take went away: drop its changes (and steps left empty). */
    void forgetTake (std::uint64_t takeId);

    void clear() noexcept { steps.clear(); position = 0; gestureOpen = false; }

private:
    std::vector<EditStep> steps;
    std::size_t position = 0;
    std::size_t limit;
    double mergeWindow;
    bool gestureOpen = false;
};
} // namespace vc
