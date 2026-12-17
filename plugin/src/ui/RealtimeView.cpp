#include "RealtimeView.h"
#include "../PluginProcessor.h"
#include "LookAndFeel.h"

namespace vocal
{
namespace
{
    const juce::Colour breathColour (0xff7fb4ff), sibilanceColour (0xffffd166), plosiveColour (0xffef6f6c);
    const juce::Colour boostColour (0xff7bd389), cutColour (0xffe07a5f);

    constexpr float kMinLufs = -60.0f, kMaxLufs = 0.0f;

    float lufsToY (float lufs, juce::Rectangle<float> r)
    {
        const float t = juce::jlimit (0.0f, 1.0f, (lufs - kMinLufs) / (kMaxLufs - kMinLufs));
        return r.getBottom() - t * r.getHeight();
    }

    juce::String lufsText (float v) { return v <= -119.0f ? juce::String ("-inf") : juce::String (v, 1); }
}

RealtimeView::RealtimeView (VocalAudioProcessor& p) : processor (p)
{
    setOpaque (false);
}

void RealtimeView::visibilityChanged()
{
    if (isVisible()) startTimerHz (30);
    else stopTimer();
}

void RealtimeView::timerCallback()
{
    push (processor.getRealtimeMeters());
}

void RealtimeView::push (const vc::rt::MeterValues& m)
{
    auto v = [this] (const params::Spec& s) { return processor.parameters.getRawParameterValue (s.id)->load(); };
    Frame f;
    f.m = m;
    const bool sidechain = processor.parameters.getRawParameterValue (params::sidechainOn)->load() > 0.5f;
    f.targetLufs = sidechain && m.sidechainLufs > -60.0f ? m.sidechainLufs + v (params::scOffset) : v (params::target);
    f.rangeDb = std::max (1.0f, v (params::range));
    history[std::size_t (head)] = f;
    head = (head + 1) % kHistory;
    count = std::min (count + 1, kHistory);
    repaint();
}

//==============================================================================
void RealtimeView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (r.toFloat(), 6.0f);
    r.reduce (12, 10);

    auto meters = r.removeFromRight (juce::jlimit (200, 300, r.getWidth() / 4));
    r.removeFromRight (12);
    paintHistory (g, r);
    paintMeters (g, meters);
}

void RealtimeView::paintHistory (juce::Graphics& g, juce::Rectangle<int> area) const
{
    g.setFont (juce::FontOptions (12.0f));
    auto labels = area.removeFromLeft (44);
    constexpr int rowH = 11;
    auto events = area.removeFromBottom (4 * rowH + 2);
    auto eventLabels = labels.removeFromBottom (events.getHeight());
    area.removeFromBottom (6);
    labels.removeFromBottom (6);
    auto gainArea = area.removeFromBottom (area.getHeight() / 3);
    auto gainLabels = labels.removeFromBottom (gainArea.getHeight());
    area.removeFromBottom (8);
    labels.removeFromBottom (8);

    const auto loud = area.toFloat();
    const auto gain = gainArea.toFloat();
    const float dx = loud.getWidth() / float (kHistory - 1);
    auto xAt = [&] (int ago) { return loud.getRight() - float (ago) * dx; };

    // --- loudness grid ---
    g.setColour (colours::background.withAlpha (0.6f));
    g.fillRect (loud);
    for (float l = -50.0f; l <= -10.0f; l += 10.0f)
    {
        const float y = lufsToY (l, loud);
        g.setColour (colours::outline);
        g.drawHorizontalLine (int (y), loud.getX(), loud.getRight());
        g.setColour (colours::dimText);
        g.drawText (juce::String (int (l)), labels.withY (int (y) - 7).withHeight (14), juce::Justification::centredRight);
    }

    // --- gain grid ---
    g.setColour (colours::background.withAlpha (0.6f));
    g.fillRect (gain);
    const float range = count > 0 ? frameAt (0).rangeDb : 12.0f;
    auto gainToY = [&] (float db) { return gain.getCentreY() - juce::jlimit (-1.0f, 1.0f, db / range) * gain.getHeight() * 0.5f; };
    g.setColour (colours::outline);
    g.drawHorizontalLine (int (gain.getCentreY()), gain.getX(), gain.getRight());
    g.setColour (colours::dimText);
    g.drawText ("+" + juce::String (int (range)), gainLabels.withHeight (14), juce::Justification::centredRight);
    g.drawText ("0 dB", gainLabels.withY (int (gain.getCentreY()) - 7).withHeight (14), juce::Justification::centredRight);
    g.drawText ("-" + juce::String (int (range)), gainLabels.withY (gainLabels.getBottom() - 14).withHeight (14), juce::Justification::centredRight);

    // --- event rows ---
    const std::array<std::pair<const char*, juce::Colour>, 4> rows { { { "Voice", colours::accent.withAlpha (0.7f) },
                                                                       { "Breath", breathColour },
                                                                       { "Sibil.", sibilanceColour },
                                                                       { "Plosive", plosiveColour } } };
    for (int row = 0; row < 4; ++row)
    {
        const auto y = float (events.getY() + row * rowH + 2);
        g.setColour (colours::dimText);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText (rows[std::size_t (row)].first, eventLabels.getX(), int (y) - 2, eventLabels.getWidth() - 6, rowH,
                    juce::Justification::centredRight);
        g.setColour (colours::background.withAlpha (0.6f));
        g.fillRect (loud.getX(), y, loud.getWidth(), 7.0f);
        g.setColour (rows[std::size_t (row)].second);
        for (int ago = 0; ago < count; ++ago)
        {
            const auto& m = frameAt (ago).m;
            const bool on = row == 0 ? m.voice : row == 1 ? m.breath : row == 2 ? m.sibilance : m.plosive;
            if (on) g.fillRect (xAt (ago) - dx * 0.5f, y, dx + 0.5f, 7.0f);
        }
    }

    if (count < 2)
    {
        g.setColour (colours::dimText);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText ("Waiting for audio... (real-time mode: insert on a vocal track)", loud.toNearestInt(), juce::Justification::centred);
        return;
    }

    // --- target (dashed), input (dim), output (accent) ---
    auto line = [&] (auto valueOf)
    {
        juce::Path p;
        bool started = false;
        for (int ago = count - 1; ago >= 0; --ago)
        {
            const float v = valueOf (frameAt (ago));
            if (v <= kMinLufs - 1.0f) { started = false; continue; }
            const juce::Point<float> pt (xAt (ago), lufsToY (v, loud));
            if (! started) { p.startNewSubPath (pt); started = true; }
            else p.lineTo (pt);
        }
        return p;
    };

    {
        juce::Path target = line ([] (const Frame& f) { return f.targetLufs; });
        juce::Path dashed;
        const float dashes[] = { 6.0f, 4.0f };
        juce::PathStrokeType (1.2f).createDashedStroke (dashed, target, dashes, 2);
        g.setColour (colours::warning.withAlpha (0.8f));
        g.fillPath (dashed);
    }
    g.setColour (colours::dimText.withAlpha (0.8f));
    g.strokePath (line ([] (const Frame& f) { return f.m.inputLufs; }), juce::PathStrokeType (1.3f));
    g.setColour (colours::accent);
    g.strokePath (line ([] (const Frame& f) { return f.m.outputLufs; }), juce::PathStrokeType (2.0f));

    // legend
    auto legend = loud.toNearestInt().reduced (8, 6).removeFromTop (14);
    g.setFont (juce::FontOptions (11.0f));
    g.setColour (colours::dimText);
    g.drawText ("LUFS", legend.removeFromLeft (40), juce::Justification::centredLeft);
    for (auto [name, colour] : { std::pair<const char*, juce::Colour> { "Output", colours::accent },
                                 { "Input", colours::dimText }, { "Target", colours::warning } })
    {
        g.setColour (colour);
        g.fillRect (legend.removeFromLeft (10).withSizeKeepingCentre (10, 3));
        legend.removeFromLeft (4);
        g.drawText (name, legend.removeFromLeft (50), juce::Justification::centredLeft);
    }

    // --- rider gain: filled around 0 dB ---
    for (int ago = 0; ago < count; ++ago)
    {
        const float db = frameAt (ago).m.riderGainDb;
        const float y = gainToY (db), y0 = gain.getCentreY();
        g.setColour ((db >= 0 ? boostColour : cutColour).withAlpha (0.75f));
        g.fillRect (xAt (ago) - dx * 0.5f, std::min (y, y0), dx + 0.5f, std::max (1.0f, std::abs (y - y0)));
    }
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("RIDER GAIN", gain.toNearestInt().reduced (8, 4), juce::Justification::topLeft);
}

void RealtimeView::paintMeters (juce::Graphics& g, juce::Rectangle<int> area) const
{
    const auto m = count > 0 ? frameAt (0).m : vc::rt::MeterValues {};
    const float range = count > 0 ? frameAt (0).rangeDb : 12.0f;
    const bool sidechain = processor.parameters.getRawParameterValue (params::sidechainOn)->load() > 0.5f;

    auto readouts = area.removeFromBottom (6 * 18 + 6);
    auto bars = area;
    const int barW = bars.getWidth() / 5;

    const float headerFont = juce::jlimit (9.0f, 11.0f, (float) barW / 4.2f);
    auto header = [&] (juce::Rectangle<int>& col, const char* name)
    {
        g.setColour (colours::dimText);
        g.setFont (juce::FontOptions (headerFont, juce::Font::bold));
        g.drawFittedText (name, col.removeFromTop (16).expanded (4, 0), juce::Justification::centred, 1, 0.75f);
        g.setFont (juce::FontOptions (headerFont));
    };
    auto bar = [&] (int i, const char* name, float lufs, juce::Colour c, bool enabled)
    {
        auto col = juce::Rectangle<int> (bars.getX() + i * barW, bars.getY(), barW, bars.getHeight()).reduced (5, 0);
        header (col, name);
        g.drawText (enabled ? lufsText (lufs) : juce::String ("off"), col.removeFromBottom (16), juce::Justification::centred);
        auto track = col.reduced (std::max (0, (col.getWidth() - 14) / 2), 2).toFloat();
        g.setColour (colours::background);
        g.fillRoundedRectangle (track, 3.0f);
        if (enabled && lufs > kMinLufs)
        {
            const float y = lufsToY (lufs, track);
            g.setColour (c);
            g.fillRoundedRectangle (track.withTop (y), 3.0f);
        }
    };
    bar (0, "IN", m.inputLufs, colours::dimText, true);
    bar (1, "OUT", m.outputLufs, colours::accent, true);
    bar (2, "VOICE", m.voiceLufs, colours::text.withAlpha (0.7f), true);
    bar (3, "SC", m.sidechainLufs, colours::warning, sidechain);

    // Rider gain, centred.
    {
        auto col = juce::Rectangle<int> (bars.getX() + 4 * barW, bars.getY(), barW, bars.getHeight()).reduced (5, 0);
        header (col, "RIDER");
        g.drawText ((m.riderGainDb >= 0 ? "+" : "") + juce::String (m.riderGainDb, 1), col.removeFromBottom (16), juce::Justification::centred);
        auto track = col.reduced (std::max (0, (col.getWidth() - 14) / 2), 2).toFloat();
        g.setColour (colours::background);
        g.fillRoundedRectangle (track, 3.0f);
        const float y0 = track.getCentreY();
        const float y = y0 - juce::jlimit (-1.0f, 1.0f, m.riderGainDb / range) * track.getHeight() * 0.5f;
        g.setColour (m.riderGainDb >= 0 ? boostColour : cutColour);
        g.fillRect (track.getX(), std::min (y, y0), track.getWidth(), std::max (1.0f, std::abs (y - y0)));
        g.setColour (colours::outline);
        g.drawHorizontalLine (int (y0), track.getX() - 3, track.getRight() + 3);
    }

    // Readouts.
    readouts.removeFromTop (6);
    g.setFont (juce::FontOptions (12.0f));
    const double sr = processor.getSampleRate() > 0 ? processor.getSampleRate() : 48000.0;
    const int latency = processor.getReportedLatency();
    const std::array<std::pair<juce::String, juce::String>, 6> lines { {
        { "Room", m.rt60 <= 0.0f ? juce::String ("learning...") : m.rt60 < 0.2f ? juce::String ("dry") : juce::String (m.rt60, 2) + " s RT60" },
        { "Noise floor", m.noiseFloorDb <= -119.0f ? juce::String ("-") : juce::String (juce::roundToInt (m.noiseFloorDb)) + " dB" },
        { "Clicks repaired", juce::String ((int) m.clicksRepaired) },
        { "Sidechain", sidechain ? (processor.hasSidechainInput() ? (m.sidechainLufs > -60.0f ? juce::String ("following") : juce::String ("no signal"))
                                                                  : juce::String ("no input"))
                                 : juce::String ("off") },
        { "Latency", juce::String (1000.0 * latency / sr, 1) + " ms (" + juce::String (latency) + ")" },
        { "CPU", juce::String (processor.getCpuLoadPercent(), 1) + " % (peak " + juce::String (processor.getCpuPeakPercent(), 1) + " %)" } } };
    for (const auto& [name, val] : lines)
    {
        auto row = readouts.removeFromTop (18);
        g.setColour (colours::dimText);
        g.drawText (name, row, juce::Justification::centredLeft);
        g.setColour (colours::text);
        g.drawText (val, row, juce::Justification::centredRight);
    }
}
} // namespace vocal
