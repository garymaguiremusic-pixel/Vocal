#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "vocalcore/cleanup/Cleanup.h"

namespace vocal
{
/** The ARA editor's main view of one take: event strip, waveform (original
    and processed), phrases and the editable gain curve.

    Event strip (top, one row per type: breath, sibilance, plosive, click):
      click          switch the event between processed and bypassed
                     (a click below the sensitivity threshold is forced on)
      right-click    menu: auto / bypass / force, amount presets
      wheel          change this event's amount by 1 % per notch
      hover          shows what is done to the event

    Gain lane:
      Draw tool   drag to paint gain (vertical position = dB)
      Lock tool   drag across a span to freeze its current gain
      Reset tool  drag across a span to return it to automatic

    Spectral lane (spectrogram, log frequency):
      Brush tool  paint a selection; Lasso tool  draw round one
      Erase tool  paint to remove selected cells
      Each new selection gets the current action (attenuate by N dB, or
      interpolate from the surrounding audio).
      right-click a selection   action, reduction presets, delete
      wheel over a selection    reduction in 1 dB steps

    Both lanes: wheel scrolls in time; Ctrl/Cmd + wheel zooms around the
    mouse; double-click (empty area) zooms to fit. */
class TakeView final : public juce::Component,
                       private juce::Timer
{
public:
    enum class Lane { Gain, Spectral };
    enum class Tool { Draw, Lock, Reset, Brush, Lasso, Erase };

    explicit TakeView (VocalAudioProcessor& processor);

    void setTool (Tool t) { tool = t; repaint(); }
    Tool getTool() const noexcept { return tool; }
    void setLane (Lane l);
    Lane getLane() const noexcept { return lane; }

    /** What the next spectral selection does. */
    void setSpectralAction (vc::SpectralAction a) { newAction = a; }
    void setSpectralGainDb (float db) { newGainDb = db; }
    vc::SpectralAction getSpectralAction() const noexcept { return newAction; }
    float getSpectralGainDb() const noexcept { return newGainDb; }
    /** Show the processed spectrogram instead of the original. */
    void setShowProcessedSpectrum (bool b) { showProcessed = b; specKey = {}; repaint(); }
    std::function<void()> onSpectralSettingsChanged;   // a selection's action/gain was changed by the user

    /** Simulate a finished brush or lasso gesture (screenshots, UI tests). */
    void addSpectralSelectionForPreview (Tool tool, const std::vector<vc::spectral::TFPoint>& points, float radiusPx = kBrushRadiusPx);
    void zoomToFit();

    /** Development preview (screenshots, UI tests): show this take instead of
        the ARA one. The view renders it itself and applies edits locally. */
    void setPreviewData (std::shared_ptr<const SourceData> data, const vc::EditDocument& edits);
    bool hasPreview() const noexcept { return preview; }

    /** Hover an event marker as if the mouse were over it (screenshots). */
    void setHoveredEventForPreview (int plannedIndex) { hovered = plannedIndex; repaint(); }
    const std::vector<vc::cleanup::PlannedEvent>& getPlannedEvents() const noexcept { return planned; }

    /** One-line status for the toolbar: analysis state and event counts. */
    juce::String getStatusText() const { return status; }
    /** Timing of the shown take (load/analysis and last render), for the status tooltip. */
    juce::String getTimingText() const { return timing; }
    std::function<void()> onStatusChanged;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static constexpr float kDbRange = 24.0f;   // gain lane spans +/- this
    static constexpr int kRowHeight = 8;       // one event-strip row
    static constexpr float kBrushRadiusPx = 9.0f;

private:
    void timerCallback() override;
    void refreshData();
    void renderPreview();
    void replan();
    /** Applies an edit to the current take as one undo step. Steps with the
        same non-zero mergeKey in quick succession (wheel) merge into one. */
    void changeEdits (const juce::String& label, std::uint64_t mergeKey, const std::function<void (vc::EditDocument&)>& change);

    // Event edits.
    void setEventOverride (const vc::cleanup::PlannedEvent& p, vc::EventAction action, float amountPercent);
    void toggleEvent (const vc::cleanup::PlannedEvent& p);
    void showEventMenu (const vc::cleanup::PlannedEvent& p);
    float overrideAmount (const vc::cleanup::PlannedEvent& p) const;
    juce::String describe (const vc::cleanup::PlannedEvent& p) const;
    bool isShown (const vc::cleanup::PlannedEvent& p) const;
    int eventAt (juce::Point<float> pos) const;
    juce::Rectangle<float> markerBounds (const vc::cleanup::PlannedEvent& p) const;

    // Spectral lane.
    void paintSpectral (juce::Graphics&, juce::Rectangle<float> lane);
    void rebuildSpectrumImage (juce::Rectangle<int> area);
    int spectralEditAt (juce::Point<float> pos) const;
    void showSpectralMenu (int editIndex);
    void finishSpectralGesture (Tool gestureTool, const std::vector<vc::spectral::TFPoint>& points, float radiusPx);
    double yToHz (float y) const;
    float hzToY (double hz) const;
    double nyquist() const;

    double xToSample (float x) const;
    float sampleToX (double sample) const;
    float dbToY (float db) const;
    float yToDb (float y) const;
    juce::Rectangle<float> stripArea() const;
    juce::Rectangle<float> laneArea() const;

    VocalAudioProcessor& processor;
    Tool tool = Tool::Draw;
    Lane lane = Lane::Gain;
    vc::SpectralAction newAction = vc::SpectralAction::Attenuate;
    float newGainDb = -24.0f;
    bool showProcessed = false;

    // Snapshot of what we draw, refreshed by the timer (message thread).
    std::shared_ptr<ModificationModel> model;
    std::shared_ptr<const SourceData> source;
    std::shared_ptr<const vc::GainCurve> finalGain, automaticGain;
    std::shared_ptr<const Peaks> processedPeaks;
    std::shared_ptr<const vc::spectral::Spectrogram> processedSpectrogram;

    // Cached spectrogram image for the current view.
    juce::Image specImage;
    struct SpecKey
    {
        const void* data = nullptr; double start = 0, length = 0; int w = 0, h = 0;
        bool operator== (const SpecKey&) const = default;
    } specKey;
    vc::EditDocument edits;
    std::vector<vc::cleanup::PlannedEvent> planned;
    const vc::AnalysisResult* plannedFor = nullptr;
    std::optional<float> roomRt60;                 // blind estimate for the status line
    std::uint64_t shownRender = 0;
    juce::String status, timing;
    double lastRenderSeconds = 0.0;

    // View: visible sample range.
    double viewStart = 0.0, viewLength = 48000.0 * 10;
    bool fitted = false;
    bool preview = false;

    // Interaction in progress.
    int hovered = -1;                // index into planned
    int hoveredEdit = -1;            // index into edits.spectralEdits
    std::optional<juce::Point<float>> mousePos;
    std::vector<vc::spectral::TFPoint> tfPoints;   // brush / lasso / erase gesture in progress
    float wheelAccumulator = 0.0f;
    std::vector<std::pair<std::int64_t, float>> strokePoints;
    std::optional<std::pair<double, double>> dragSpan;
};
} // namespace vocal
