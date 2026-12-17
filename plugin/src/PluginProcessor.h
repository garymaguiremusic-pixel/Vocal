#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Parameters.h"
#include "ara/Models.h"

#include "vocalcore/rt/RealtimeChain.h"

namespace vocal
{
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
    /** True when the sidechain input is present and enabled. */
    bool hasSidechainInput() const;

    /** Editor size, saved with the plug-in state. Message thread only. */
    int editorWidth = 1100, editorHeight = 680;

    //==============================================================================
    // ARA session (message thread only)

    /** Takes the knobs and the editor act on: the host's selection if it has
        one, otherwise the regions this instance plays. */
    std::vector<std::shared_ptr<ModificationModel>> getTargetModels();

    /** The take shown in the editor view (first target), or null. */
    std::shared_ptr<ModificationModel> getCurrentModel();

    /** Applies a change to the current take's edit document (one undo step in M8). */
    void editCurrent (const std::function<void (vc::EditDocument&)>& change);

private:
    void didBindToARA() noexcept override;
    void onNewSelection (const juce::ARAViewSelection&) override;
    void timerCallback() override;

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
};
} // namespace vocal
