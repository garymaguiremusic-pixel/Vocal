// Development tool: renders the plug-in editor with a synthetic analysed take
// and writes a PNG, so UI changes can be reviewed without a DAW.
//   editor_snapshot <out.png> [width height]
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

    testsig::ReferenceTake take;
    auto data = std::make_shared<vocal::SourceData>();
    auto audio = std::make_shared<vc::AudioBuffer> (1, take.audio.size(), take.sr);
    audio->channels[0] = take.audio;
    data->analysis = std::make_shared<vc::AnalysisResult> (vc::analysis::analyze (take.audio, take.sr));
    data->peaks = vocal::computePeaks (*audio);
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
    ed->refreshMode();
    ed->resized();

    const auto image = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
    out.deleteFile();
    juce::FileOutputStream stream (out);
    juce::PNGImageFormat().writeImageToStream (image, stream);
    std::printf ("wrote %s (%dx%d)\n", out.getFullPathName().toRawUTF8(), image.getWidth(), image.getHeight());
    return 0;
}
