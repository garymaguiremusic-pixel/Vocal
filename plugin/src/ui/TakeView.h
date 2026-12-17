#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"

namespace vocal
{
/** The ARA editor's main view of one take: waveform (original and levelled),
    phrases, detected events, and the editable gain curve.

    Mouse:
      Draw tool   drag to paint gain (vertical position = dB)
      Lock tool   drag across a span to freeze its current gain
      Reset tool  drag across a span to return it to automatic
      wheel       scroll in time; Ctrl/Cmd + wheel zooms around the mouse
      double-click (empty area) zoom to fit */
class TakeView final : public juce::Component,
                       private juce::Timer
{
public:
    enum class Tool { Draw, Lock, Reset };

    explicit TakeView (VocalAudioProcessor& processor);

    void setTool (Tool t) { tool = t; repaint(); }
    Tool getTool() const noexcept { return tool; }
    void zoomToFit();

    /** Development preview (screenshots, UI tests): show this data instead of
        the ARA take. Edits are applied to the preview overrides directly. */
    void setPreviewData (std::shared_ptr<const SourceData> data,
                         std::shared_ptr<const vc::GainCurve> finalCurve,
                         std::shared_ptr<const vc::GainCurve> automaticCurve,
                         std::vector<vc::CurveOverride> previewOverrides);
    bool hasPreview() const noexcept { return preview; }

    /** One-line status for the toolbar: analysis state and event counts. */
    juce::String getStatusText() const { return status; }
    std::function<void()> onStatusChanged;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static constexpr float kDbRange = 24.0f;   // gain lane spans +/- this

private:
    void timerCallback() override;
    void refreshData();

    double xToSample (float x) const;
    float sampleToX (double sample) const;
    float dbToY (float db) const;
    float yToDb (float y) const;
    juce::Rectangle<float> laneArea() const;

    VocalAudioProcessor& processor;
    Tool tool = Tool::Draw;

    // Snapshot of what we draw, refreshed by the timer (message thread).
    std::shared_ptr<ModificationModel> model;
    std::shared_ptr<const SourceData> source;
    std::shared_ptr<const vc::GainCurve> finalGain, automaticGain;
    std::vector<vc::CurveOverride> overrides;
    std::uint64_t shownRender = 0;
    juce::String status;

    // View: visible sample range.
    double viewStart = 0.0, viewLength = 48000.0 * 10;
    bool fitted = false;
    bool preview = false;

    // Interaction in progress.
    std::vector<std::pair<std::int64_t, float>> strokePoints;
    std::optional<std::pair<double, double>> dragSpan;
};
} // namespace vocal
