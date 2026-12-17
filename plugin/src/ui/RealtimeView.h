#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "vocalcore/rt/RealtimeChain.h"

#include <array>

namespace vocal
{
class VocalAudioProcessor;

/** Real-time mode display: the last eight seconds of input/output loudness,
    the rider's target and gain, detected events, plus level meters and the
    room, noise floor, click count and latency. Reads the chain's lock-free
    meters 30 times a second; nothing here touches the audio thread. */
class RealtimeView final : public juce::Component,
                           private juce::Timer
{
public:
    explicit RealtimeView (VocalAudioProcessor&);

    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

    /** Adds one display frame (the timer does this; tests and the snapshot tool may too). */
    void push (const vc::rt::MeterValues& m);

private:
    void timerCallback() override;

    struct Frame
    {
        vc::rt::MeterValues m;
        float targetLufs = -18.0f;
        float rangeDb = 12.0f;
    };

    static constexpr int kHistory = 240;   // 8 s at 30 Hz
    std::array<Frame, kHistory> history {};
    int count = 0, head = 0;

    const Frame& frameAt (int ago) const noexcept { return history[std::size_t ((head - 1 - ago + 2 * kHistory) % kHistory)]; }

    void paintHistory (juce::Graphics&, juce::Rectangle<int> area) const;
    void paintMeters (juce::Graphics&, juce::Rectangle<int> area) const;

    VocalAudioProcessor& processor;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RealtimeView)
};
} // namespace vocal
