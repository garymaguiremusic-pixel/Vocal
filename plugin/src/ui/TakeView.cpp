#include "TakeView.h"
#include "LookAndFeel.h"

#include "vocalcore/level/Leveler.h"

namespace vocal
{
namespace
{
    juce::Colour eventColour (vc::EventType t)
    {
        switch (t)
        {
            case vc::EventType::Breath:    return juce::Colour (0xff7fb4ff);
            case vc::EventType::Sibilance: return juce::Colour (0xffffd166);
            case vc::EventType::Plosive:   return juce::Colour (0xffef6f6c);
            case vc::EventType::Click:     return juce::Colour (0xffc792ea);
        }
        return juce::Colours::white;
    }

    const juce::Colour drawnColour  { 0xffe0a458 };
    const juce::Colour lockedColour { 0xff9aa5b1 };
}

TakeView::TakeView (VocalAudioProcessor& p) : processor (p)
{
    setOpaque (true);
    startTimerHz (20);
}

//==============================================================================
void TakeView::timerCallback()
{
    refreshData();
}

void TakeView::setPreviewData (std::shared_ptr<const SourceData> data,
                               std::shared_ptr<const vc::GainCurve> finalCurve,
                               std::shared_ptr<const vc::GainCurve> automaticCurve,
                               std::vector<vc::CurveOverride> previewOverrides)
{
    preview = true;
    source = std::move (data);
    finalGain = std::move (finalCurve);
    automaticGain = std::move (automaticCurve);
    overrides = std::move (previewOverrides);
    fitted = false;
    refreshData();
}

void TakeView::refreshData()
{
    if (preview)
    {
        if (! fitted) zoomToFit();
        const auto& a = *source->analysis;
        int counts[4] = {};
        for (const auto& e : a.events) ++counts[(int) e.type];
        status = "PREVIEW | " + juce::String (a.phrases.size()) + " phrases, " + juce::String (a.words.size()) + " words | "
               + juce::String (counts[0]) + " breaths, " + juce::String (counts[1]) + " sibilants, "
               + juce::String (counts[2]) + " plosives | " + juce::String (a.integratedLufs, 1) + " LUFS";
        if (onStatusChanged) onStatusChanged();
        return;
    }

    auto current = processor.getCurrentModel();
    bool changed = current != model;
    model = current;

    juce::String newStatus;
    if (! processor.isARAMode())
        newStatus = "Real-time mode";
    else if (model == nullptr)
        newStatus = "No take: add the plug-in to a clip/event to edit it with ARA";
    else
    {
        auto src = model->getSource().getLatest();
        if (src != source) { source = src; changed = true; }

        {
            vc::SnapshotSlot<RenderedData>::Reader r (model->rendered);
            if (r && r->renderGeneration != shownRender)
            {
                shownRender = r->renderGeneration;
                finalGain = r->finalGain;
                automaticGain = r->automaticGain;
                changed = true;
            }
        }

        auto ov = model->getEdits().gainOverrides;
        if (ov != overrides) { overrides = std::move (ov); changed = true; }

        if (source == nullptr || source->analysis == nullptr)
            newStatus = "Analysing take...";
        else
        {
            const auto& a = *source->analysis;
            int counts[4] = {};
            for (const auto& e : a.events) ++counts[(int) e.type];
            newStatus = juce::String (a.phrases.size()) + " phrases, " + juce::String (a.words.size()) + " words | "
                      + juce::String (counts[0]) + " breaths, " + juce::String (counts[1]) + " sibilants, "
                      + juce::String (counts[2]) + " plosives, " + juce::String (counts[3]) + " click candidates | "
                      + juce::String (a.integratedLufs, 1) + " LUFS";
            if (! model->isUpToDate()) newStatus << " | rendering...";
        }
    }

    if (newStatus != status)
    {
        status = newStatus;
        if (onStatusChanged) onStatusChanged();
    }

    if (source != nullptr && ! fitted)
        zoomToFit();

    if (changed)
        repaint();
}

void TakeView::zoomToFit()
{
    if (source == nullptr || source->audio == nullptr) return;
    viewStart = 0.0;
    viewLength = juce::jmax (1.0, (double) source->audio->numSamples());
    fitted = true;
    repaint();
}

//==============================================================================
juce::Rectangle<float> TakeView::laneArea() const { return getLocalBounds().toFloat().reduced (0, 18).withTrimmedTop (4); }
double TakeView::xToSample (float x) const { return viewStart + (double) x / juce::jmax (1, getWidth()) * viewLength; }
float TakeView::sampleToX (double s) const { return (float) ((s - viewStart) / viewLength * getWidth()); }

float TakeView::dbToY (float db) const
{
    const auto lane = laneArea();
    return juce::jmap (juce::jlimit (-kDbRange, kDbRange, db), kDbRange, -kDbRange, lane.getY(), lane.getBottom());
}

float TakeView::yToDb (float y) const
{
    const auto lane = laneArea();
    return std::round (juce::jmap (y, lane.getY(), lane.getBottom(), kDbRange, -kDbRange) * 2.0f) / 2.0f;   // 0.5 dB grid
}

void TakeView::resized() {}

//==============================================================================
void TakeView::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    const auto lane = laneArea();
    const float w = (float) getWidth();

    if (source == nullptr || source->audio == nullptr)
    {
        g.setColour (colours::dimText);
        g.drawText (status, getLocalBounds(), juce::Justification::centred);
        return;
    }

    const double sr = source->audio->sampleRate;
    const auto* analysis = source->analysis.get();

    // Phrases: subtle bands.
    if (analysis != nullptr)
    {
        g.setColour (colours::accent.withAlpha (0.06f));
        for (const auto& p : analysis->phrases)
        {
            const float x0 = sampleToX ((double) p.start), x1 = sampleToX ((double) p.end);
            if (x1 >= 0 && x0 <= w)
                g.fillRect (juce::Rectangle<float> (x0, lane.getY(), x1 - x0, lane.getHeight()));
        }
    }

    // Time ruler (seconds).
    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (11.0f));
    const double secondsVisible = viewLength / sr;
    const double step = secondsVisible > 120 ? 10 : secondsVisible > 30 ? 5 : secondsVisible > 8 ? 1 : secondsVisible > 2 ? 0.25 : 0.05;
    for (double t = std::ceil (viewStart / sr / step) * step; t * sr < viewStart + viewLength; t += step)
    {
        const float x = sampleToX (t * sr);
        g.drawVerticalLine ((int) x, (float) getHeight() - 16, (float) getHeight() - 10);
        g.drawText (juce::String (t, step < 1 ? 2 : 0) + "s", juce::Rectangle<float> (x + 2, (float) getHeight() - 16, 60, 14), juce::Justification::left);
    }

    // Waveform: original (dim) and levelled (bright), from min/max peaks.
    const auto mid = lane.getCentreY();
    const auto halfH = lane.getHeight() * 0.48f;
    const auto& peaks = source->peaks;
    for (int px = 0; px < getWidth(); ++px)
    {
        const auto s0 = (std::int64_t) xToSample ((float) px), s1 = (std::int64_t) xToSample ((float) px + 1);
        const auto b0 = (size_t) juce::jmax<std::int64_t> (0, s0 / SourceData::peakBucket);
        const auto b1 = (size_t) juce::jmax<std::int64_t> ((std::int64_t) b0 + 1, s1 / SourceData::peakBucket);
        if (b0 >= peaks.size()) break;

        float lo = 0, hi = 0;
        for (auto b = b0; b < juce::jmin (b1, peaks.size()); ++b) { lo = juce::jmin (lo, peaks[b].first); hi = juce::jmax (hi, peaks[b].second); }

        g.setColour (colours::dimText.withAlpha (0.35f));
        g.drawVerticalLine (px, mid - hi * halfH, mid - lo * halfH + 1);

        if (finalGain != nullptr)
        {
            const float gain = juce::Decibels::decibelsToGain (finalGain->atSample ((s0 + s1) / 2));
            g.setColour (colours::accent.withAlpha (0.55f));
            g.drawVerticalLine (px, mid - juce::jmin (1.0f, hi * gain) * halfH, mid - juce::jmax (-1.0f, lo * gain) * halfH + 1);
        }
    }

    // Event markers (shared analysis): coloured ticks along the top of the lane.
    if (analysis != nullptr)
        for (const auto& e : analysis->events)
        {
            const float x0 = sampleToX ((double) e.start), x1 = juce::jmax (x0 + 2.0f, sampleToX ((double) e.end));
            if (x1 < 0 || x0 > w) continue;
            if (e.type == vc::EventType::Click && e.strength < 6.0f) continue;   // weak candidates stay hidden
            g.setColour (eventColour (e.type).withAlpha (0.85f));
            g.fillRect (juce::Rectangle<float> (x0, lane.getY(), x1 - x0, 4.0f));
        }

    // 0 dB line.
    g.setColour (colours::outline.brighter (0.2f));
    g.drawHorizontalLine ((int) dbToY (0.0f), 0, w);

    // Overrides: shaded spans behind the curve.
    for (const auto& o : overrides)
    {
        const float x0 = sampleToX ((double) o.start), x1 = sampleToX ((double) o.end());
        g.setColour ((o.locked ? lockedColour : drawnColour).withAlpha (0.12f));
        g.fillRect (juce::Rectangle<float> (x0, lane.getY(), x1 - x0, lane.getHeight()));
    }

    // Automatic curve (thin) and final curve (thick).
    auto pathFor = [&] (const vc::GainCurve& c)
    {
        juce::Path p;
        for (int px = 0; px <= getWidth(); px += 2)
        {
            const auto y = dbToY (c.atSample ((std::int64_t) xToSample ((float) px)));
            if (px == 0) p.startNewSubPath (0, y); else p.lineTo ((float) px, y);
        }
        return p;
    };
    if (automaticGain != nullptr && ! overrides.empty())
    {
        g.setColour (colours::text.withAlpha (0.25f));
        g.strokePath (pathFor (*automaticGain), juce::PathStrokeType (1.0f));
    }
    if (finalGain != nullptr)
    {
        g.setColour (colours::text);
        g.strokePath (pathFor (*finalGain), juce::PathStrokeType (2.0f));
    }

    // Live stroke / span preview.
    if (! strokePoints.empty())
    {
        juce::Path p;
        for (size_t i = 0; i < strokePoints.size(); ++i)
        {
            const juce::Point<float> pt (sampleToX ((double) strokePoints[i].first), dbToY (strokePoints[i].second));
            if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
        }
        g.setColour (drawnColour);
        g.strokePath (p, juce::PathStrokeType (2.0f));
    }
    if (dragSpan)
    {
        const float x0 = sampleToX (juce::jmin (dragSpan->first, dragSpan->second));
        const float x1 = sampleToX (juce::jmax (dragSpan->first, dragSpan->second));
        g.setColour ((tool == Tool::Lock ? lockedColour : colours::warning).withAlpha (0.25f));
        g.fillRect (juce::Rectangle<float> (x0, lane.getY(), x1 - x0, lane.getHeight()));
    }

    // dB scale labels.
    g.setColour (colours::dimText);
    for (float db : { -18.0f, -12.0f, -6.0f, 0.0f, 6.0f, 12.0f, 18.0f })
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db) + " dB",
                    juce::Rectangle<float> (w - 52, dbToY (db) - 7, 48, 14), juce::Justification::right);
}

//==============================================================================
void TakeView::mouseDown (const juce::MouseEvent& e)
{
    if (source == nullptr || model == nullptr) return;
    if (tool == Tool::Draw)
        strokePoints = { { (std::int64_t) xToSample ((float) e.x), yToDb ((float) e.y) } };
    else
        dragSpan = std::make_pair (xToSample ((float) e.x), xToSample ((float) e.x));
    repaint();
}

void TakeView::mouseDrag (const juce::MouseEvent& e)
{
    if (tool == Tool::Draw && ! strokePoints.empty())
        strokePoints.emplace_back ((std::int64_t) xToSample ((float) e.x), yToDb ((float) e.y));
    else if (dragSpan)
        dragSpan->second = xToSample ((float) e.x);
    repaint();
}

void TakeView::mouseUp (const juce::MouseEvent&)
{
    if (source == nullptr || source->analysis == nullptr || model == nullptr)
    {
        strokePoints.clear(); dragSpan.reset(); return;
    }

    const int hop = source->analysis->frames.hopSamples;
    const auto length = (std::int64_t) source->audio->numSamples();
    auto clampS = [length] (double s) { return juce::jlimit<std::int64_t> (0, length, (std::int64_t) s); };

    if (tool == Tool::Draw && ! strokePoints.empty())
    {
        for (auto& [s, db] : strokePoints) s = clampS ((double) s);
        auto pts = strokePoints;
        processor.editCurrent ([&] (vc::EditDocument& d) { d.gainOverrides = vc::level::drawOverride (d.gainOverrides, hop, pts); });
    }
    else if (dragSpan)
    {
        const auto a = clampS (juce::jmin (dragSpan->first, dragSpan->second));
        const auto b = clampS (juce::jmax (dragSpan->first, dragSpan->second));
        if (b > a)
        {
            if (tool == Tool::Lock && finalGain != nullptr)
            {
                auto curve = finalGain;
                processor.editCurrent ([&] (vc::EditDocument& d) { d.gainOverrides = vc::level::lockRange (d.gainOverrides, *curve, a, b); });
            }
            else if (tool == Tool::Reset)
                processor.editCurrent ([&] (vc::EditDocument& d) { d.gainOverrides = vc::level::resetRange (d.gainOverrides, hop, a, b); });
        }
    }
    strokePoints.clear();
    dragSpan.reset();
    refreshData();
    repaint();
}

void TakeView::mouseDoubleClick (const juce::MouseEvent&)
{
    zoomToFit();
}

void TakeView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (source == nullptr || source->audio == nullptr) return;
    const double total = (double) source->audio->numSamples();

    if (e.mods.isCommandDown())
    {
        const double anchor = xToSample ((float) e.x);
        const double factor = std::pow (0.8, wheel.deltaY * 4.0);
        viewLength = juce::jlimit (source->audio->sampleRate * 0.05, total, viewLength * factor);
        viewStart = anchor - (anchor - viewStart) * factor;
    }
    else
    {
        const float delta = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
        viewStart -= delta * viewLength * 0.25;
    }
    viewStart = juce::jlimit (0.0, juce::jmax (0.0, total - viewLength), viewStart);
    repaint();
}
} // namespace vocal
