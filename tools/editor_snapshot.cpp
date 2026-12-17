// Development tool: renders the plug-in editor with a synthetic analysed take
// and writes a PNG, so UI changes can be reviewed without a DAW.
//   editor_snapshot <out.png> [width height] [spectral [after] | realtime [delta]]
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"
#include "ui/PluginEditor.h"

#include "../core/tests/TestSignals.h"
#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/level/Leveler.h"

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File out (juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "editor.png"));
    const int w = argc > 3 ? std::atoi (argv[2]) : 1200, h = argc > 3 ? std::atoi (argv[3]) : 720;

    const bool spectral = argc > 4 && juce::String (argv[4]) == "spectral";
    const bool realtimeMode = argc > 4 && juce::String (argv[4]) == "realtime";

    if (realtimeMode)
    {
        // Real-time mode: run the processor as an insert on eight seconds of
        // phrases at uneven levels (with breaths and "s" sounds) over a
        // backing mix on the sidechain that gets louder halfway.
        const double sr = 48000.0;
        const auto n = (size_t) (8.0 * sr);
        std::vector<float> voice (n, 0.0f), music (n, 0.0f);
        testsig::addFloor (voice, -64.0f);
        const float levels[] = { -14.0f, -22.0f, -16.0f, -26.0f, -15.0f };
        for (int k = 0; k < 5; ++k)
        {
            const double t0 = 0.3 + 1.55 * k;
            testsig::addNoise (voice, sr, t0, 0.25, 300, 3500, -40.0f, 20 + (unsigned) k);              // breath
            testsig::addVowel (voice, sr, t0 + 0.3, 0.8, 190.0 + 12.0 * k, levels[k], k + 1);
            testsig::addNoise (voice, sr, t0 + 1.1, 0.12, 5000, 11000, levels[k] - 8.0f, 40 + (unsigned) k);   // "s"
        }
        testsig::addNoise (music, sr, 0.0, 4.0, 60, 9000, -30.0f, 5);
        testsig::addNoise (music, sr, 3.5, 4.5, 60, 9000, -25.0f, 6);

        vocal::VocalAudioProcessor processor;
        processor.enableAllBuses();
        processor.parameters.getParameter (vocal::params::sidechainOn)->setValueNotifyingHost (1.0f);
        auto* offset = processor.parameters.getParameter (vocal::params::scOffset.id);
        offset->setValueNotifyingHost (offset->convertTo0to1 (4.0f));
        auto* iso = processor.parameters.getParameter (vocal::params::isolation.id);
        iso->setValueNotifyingHost (iso->convertTo0to1 (40.0f));
        if (argc > 5 && juce::String (argv[5]) == "delta")
            processor.parameters.getParameter (vocal::params::deltaListen)->setValueNotifyingHost (1.0f);
        processor.prepareToPlay (sr, 512);

        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        auto* ed = dynamic_cast<vocal::VocalAudioProcessorEditor*> (editor.get());
        ed->setSize (w, h);
        ed->refreshMode();
        ed->resized();

        juce::AudioBuffer<float> buffer (processor.getTotalNumInputChannels(), 512);
        juce::MidiBuffer midi;
        size_t sinceFrame = 0;
        for (size_t pos = 0; pos + 512 <= n; pos += 512)
        {
            buffer.clear();
            for (int c = 0; c < 2; ++c) buffer.copyFrom (c, 0, voice.data() + pos, 512);
            for (int c = 2; c < buffer.getNumChannels(); ++c) buffer.copyFrom (c, 0, music.data() + pos, 512);
            processor.processBlock (buffer, midi);
            if ((sinceFrame += 512) >= 1600) { sinceFrame -= 1600; ed->getRealtimeView().push (processor.getRealtimeMeters()); }
        }

        const auto image = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        out.deleteFile();
        juce::FileOutputStream stream (out);
        juce::PNGImageFormat().writeImageToStream (image, stream);
        std::printf ("wrote %s (%dx%d), latency %d samples\n", out.getFullPathName().toRawUTF8(), image.getWidth(), image.getHeight(),
                     processor.getLatencySamples());
        return 0;
    }

    testsig::ReferenceTake take;
    if (spectral)
    {
        // Something for the spectral editor: a chair squeak under the quiet
        // phrase and a cough after it.
        const auto s0 = (size_t) (2.95 * take.sr), s1 = (size_t) (3.20 * take.sr), ramp = (size_t) (0.01 * take.sr);
        for (size_t i = s0; i < s1; ++i)
        {
            const float env = std::min ({ 1.0f, (float) (i - s0) / (float) ramp, (float) (s1 - i) / (float) ramp });
            take.audio[i] += 0.03f * env * std::sin (2.0f * 3.14159265f * 6200.0f * (float) i / (float) take.sr);
        }
        testsig::addNoise (take.audio, take.sr, 3.75, 0.20, 200, 9000, -24.0f, 77);
    }
    auto data = std::make_shared<vocal::SourceData>();
    auto audio = std::make_shared<vc::AudioBuffer> (1, take.audio.size(), take.sr);
    audio->channels[0] = take.audio;
    data->analysis = std::make_shared<vc::AnalysisResult> (vc::analysis::analyze (take.audio, take.sr));
    data->peaks = vocal::computePeaks (*audio);
    data->spectrogram = std::make_shared<const vc::spectral::Spectrogram> (vc::spectral::computeSpectrogram (*audio));
    data->audio = audio;

    vc::EditDocument doc;
    doc.leveler = { -18.0f, 12.0f, 50.0f, 30.0f, true };
    const int hop = data->analysis->frames.hopSamples;
    auto at = [&] (double s) { return (std::int64_t) (s * take.sr); };
    doc.gainOverrides = vc::level::drawOverride ({}, hop, { { at (1.50), 2.0f }, { at (1.65), -4.0f }, { at (1.80), -1.0f } });
    const auto autoCurve = vc::level::automaticCurve (*data->analysis, doc.leveler);
    doc.gainOverrides = vc::level::lockRange (doc.gainOverrides, autoCurve, at (2.7), at (3.1));
    // Per-event edits: bypass the second sibilant, half-strength breath.
    for (const auto& e : data->analysis->events)
    {
        if (e.type == vc::EventType::Sibilance && e.start > at (3.0))
            doc.eventOverrides.push_back ({ e.type, e.start, e.end, vc::EventAction::Bypass, 100.0f });
        if (e.type == vc::EventType::Breath)
            doc.eventOverrides.push_back ({ e.type, e.start, e.end, vc::EventAction::Auto, 50.0f });
    }

    vocal::VocalAudioProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* ed = dynamic_cast<vocal::VocalAudioProcessorEditor*> (editor.get());
    ed->setSize (w, h);
    auto& view = ed->getTakeView();
    view.setPreviewData (data, doc);

    // Hover the in-word click so its description shows.
    const auto& planned = view.getPlannedEvents();
    for (size_t i = 0; i < planned.size(); ++i)
        if (planned[i].event.type == vc::EventType::Click && planned[i].event.start > at (1.6) && planned[i].event.start < at (1.8))
            view.setHoveredEventForPreview ((int) i);
    auto sec = [&] (double s) { return s * take.sr; };
    if (spectral)
    {
        ed->selectLane (vocal::TakeView::Lane::Spectral);
        view.addSpectralSelectionForPreview (vocal::TakeView::Tool::Lasso,
            { { sec (2.90), 5200 }, { sec (3.25), 5200 }, { sec (3.25), 7400 }, { sec (2.90), 7400 } });
        view.setSpectralAction (vc::SpectralAction::Interpolate);
        view.addSpectralSelectionForPreview (vocal::TakeView::Tool::Brush,
            { { sec (3.78), 400 }, { sec (3.85), 1500 }, { sec (3.92), 6000 } }, 26.0f);
        if (argc > 5 && juce::String (argv[5]) == "after")
            view.setShowProcessedSpectrum (true);
    }
    ed->refreshMode();
    ed->resized();

    const auto image = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
    out.deleteFile();
    juce::FileOutputStream stream (out);
    juce::PNGImageFormat().writeImageToStream (image, stream);
    std::printf ("wrote %s (%dx%d)\n", out.getFullPathName().toRawUTF8(), image.getWidth(), image.getHeight());
    return 0;
}
