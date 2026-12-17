#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Parameters.h"
#include "ara/Models.h"

#include "vocalcore/ABCompare.h"
#include "vocalcore/EditHistory.h"
#include "vocalcore/rt/RealtimeChain.h"

namespace vocal
{
class DocumentController;

class VocalAudioProcessor final : public juce::AudioProcessor,
                                  public juce::AudioProcessorARAExtension,
                                  private juce::ARAEditorView::Listener,
                                  private juce::Timer
{
public:
    VocalAudioProcessor();
    ~VocalAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override    { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    juce::AudioProcessorValueTreeState parameters;

    /** True when the host uses this instance through ARA. */
    bool isARAMode() const noexcept { return isBoundToARA(); }

    /** Real-time mode meters (any thread, lock-free). */
    vc::rt::MeterValues getRealtimeMeters() const noexcept { return realtime.meters(); }
    /** Latency reported to the host, in samples (0 in ARA mode). */
    int getReportedLatency() const noexcept { return getLatencySamples(); }

    /** Share of the real-time budget spent in processBlock: time taken over
        the block's duration, smoothed over about 1 s. Peak is the worst
        single block in the last ~2 s. Measured on the audio thread with a
        clock read and atomics only. */
    float getCpuLoadPercent() const noexcept { return cpuLoad.load (std::memory_order_relaxed); }
    float getCpuPeakPercent() const noexcept { return cpuPeak.load (std::memory_order_relaxed); }
    /** True when the sidechain input is present and enabled. */
    bool hasSidechainInput() const;

    /** Editor size, saved with the plug-in state. Message thread only. */
    int editorWidth = 1100, editorHeight = 680;
    static constexpr int minEditorWidth = 800, minEditorHeight = 500, maxEditorWidth = 3840, maxEditorHeight = 2160;

    //==============================================================================
    // ARA session (message thread only)

    /** Takes the knobs and the editor act on: the host's selection if it has
        one, otherwise the regions this instance plays. */
    std::vector<std::shared_ptr<ModificationModel>> getTargetModels();

    /** The take shown in the editor view (first target), or null. */
    std::shared_ptr<ModificationModel> getCurrentModel();

    /** Applies a change to the current take's edit document (one undo step in M8). */
    void editCurrent (const std::function<void (vc::EditDocument&)>& change,
                      const juce::String& label = "Edit", std::uint64_t mergeKey = 0);

    //==============================================================================
    // Undo history (ARA mode; message thread). Real-time mode settings are
    // host parameters, so the host's own undo covers them.
    bool canUndo();
    bool canRedo();
    juce::String undoLabel();
    juce::String redoLabel();
    void undo();
    void redo();
    /** Labels of every step, and how many are applied. */
    std::pair<juce::StringArray, int> historySteps();
    void jumpToHistory (int position);
    /** Ends a knob gesture so the next move starts a new undo step. */
    void closeEditGesture();

    //==============================================================================
    // A/B compare of all knob settings (both modes; message thread).
    vc::ABCompare::Slot activeABSlot() const noexcept { return ab.active(); }
    void switchAB (vc::ABCompare::Slot slot);
    void copyABToOther();

private:
    void didBindToARA() noexcept override;
    void onNewSelection (const juce::ARAViewSelection&) override;
    void timerCallback() override;
    void historyMoved();
    std::uint64_t seenHistoryRevision = 0;
    DocumentController* getVocalDocumentController() const noexcept;
    vc::ABCompare::Values currentKnobValues() const;
    void loadKnobValues (const vc::ABCompare::Values&);
    juce::String describeKnobChange() const;

    vc::ABCompare ab;
    juce::String pendingEditLabel;   // label for the next knob step (A/B switch)

    vc::LevelerSettings levelerFromParams() const;
    vc::CleanupSettings cleanupFromParams() const;
    vc::RestoreSettings restoreFromParams() const;
    void loadParamsFrom (const vc::EditDocument&);

    std::vector<std::weak_ptr<ModificationModel>> selectedModels;
    std::weak_ptr<ModificationModel> lastCurrent;
    vc::LevelerSettings appliedLeveler;
    vc::CleanupSettings appliedCleanup;
    vc::RestoreSettings appliedRestore;

    void processRealtime (juce::AudioBuffer<float>& buffer);
    vc::rt::Settings realtimeFromParams() const noexcept;
    void updateLatency();

    // Real-time mode (audio thread only after prepareToPlay)
    vc::rt::Chain realtime;
    juce::AudioBuffer<float> bypassDelay;   // keeps the latency when the host bypasses us
    int bypassPos = 0;

    // Cached parameter values (lock-free reads on the audio thread)
    std::array<std::atomic<float>*, params::all.size()> paramValues {};
    std::atomic<float>* deltaValue = nullptr;
    std::atomic<float>* sidechainValue = nullptr;
    float value (const params::Spec& s) const noexcept;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalAudioProcessor)
    std::atomic<float> cpuLoad { 0.0f }, cpuPeak { 0.0f };
    double cpuPeakAge = 0.0, preparedRate = 0.0;
    void measureCpu (std::int64_t startTicks, int numSamples) noexcept;
};
} // namespace vocal
