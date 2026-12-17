#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace vocal
{
/** Rotary knob that always moves in whole steps of 1.0.

    - Dragging and typing snap to 1.0 (the parameter range has interval 1.0).
    - Each mouse-wheel notch moves exactly one step. Trackpads and smooth
      wheels accumulate until they have moved the equivalent of one notch.
    - Double-click returns to the default value.
    Each wheel step is wrapped in a gesture so hosts can record automation. */
class StepKnob final : public juce::Slider
{
public:
    static constexpr double kStep = 1.0;

    StepKnob()
        : juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow)
    {
        setScrollWheelEnabled (true);
        setVelocityBasedMode (false);
        setMouseDragSensitivity (220);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (! isEnabled() || ! isScrollWheelEnabled())
        {
            juce::Component::mouseWheelMove (e, wheel);
            return;
        }

        const int steps = stepsForWheel (wheel, accumulated);
        if (steps == 0)
            return;

        const double next = juce::jlimit (getMinimum(), getMaximum(),
                                          std::round ((getValue() + steps * kStep) / kStep) * kStep);
        if (! juce::approximatelyEqual (next, getValue()))
        {
            const juce::Slider::ScopedDragNotification gesture (*this);
            setValue (next, juce::sendNotificationSync);
        }
    }

    /** Converts one wheel event into whole steps (exposed for clarity/testing). */
    static int stepsForWheel (const juce::MouseWheelDetails& wheel, float& accumulator)
    {
        float delta = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? -wheel.deltaX : wheel.deltaY;
        if (wheel.isReversed)
            delta = -delta;

        if (! wheel.isSmooth)
        {
            accumulator = 0.0f;
            return delta > 0.0f ? 1 : (delta < 0.0f ? -1 : 0);   // one notch = one step
        }

        // Smooth scrolling: about 0.05 of travel per step feels like a notch.
        constexpr float threshold = 0.05f;
        accumulator += delta;
        const int steps = (int) (accumulator / threshold);
        accumulator -= (float) steps * threshold;
        return steps;
    }

private:
    float accumulated = 0.0f;
};
} // namespace vocal
