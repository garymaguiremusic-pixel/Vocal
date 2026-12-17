#include "TakeView.h"
#include "LookAndFeel.h"
#include "StepKnob.h"

#include "../ara/Renderer.h"
#include "vocalcore/level/Leveler.h"
#include "vocalcore/restore/Restoration.h"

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

    constexpr int kStripTop = 4;
    constexpr int kStripRows = 4;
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

void TakeView::setPreviewData (std::shared_ptr<const SourceData> data, const vc::EditDocument& previewEdits)
{
    preview = true;
    source = std::move (data);
    edits = previewEdits;
    fitted = false;
    renderPreview();
    refreshData();
}

void TakeView::renderPreview()
{
    if (source == nullptr) return;
    if (auto r = renderModification (*source, edits, {}))
    {
        finalGain = r->finalGain;
        automaticGain = r->automaticGain;
        processedPeaks = r->peaks;
        processedSpectrogram = r->spectrogram;
    }
    replan();
    repaint();
}

void TakeView::replan()
{
    const auto* analysis = source != nullptr ? source->analysis.get() : nullptr;
    if (analysis != plannedFor)
        roomRt60 = analysis != nullptr ? vc::restore::estimateRt60 (*analysis) : std::nullopt;
    plannedFor = analysis;
    planned = analysis != nullptr ? vc::cleanup::plan (*analysis, edits) : std::vector<vc::cleanup::PlannedEvent> {};
    if (hovered >= (int) planned.size()) hovered = -1;
}

void TakeView::changeEdits (const juce::String& label, std::uint64_t mergeKey, const std::function<void (vc::EditDocument&)>& change)
{
    if (preview)
    {
        change (edits);
        renderPreview();
        return;
    }
    processor.editCurrent (change, label, mergeKey);
    refreshData();
}

void TakeView::refreshData()
{
    bool changed = false;
    juce::String newStatus;

    if (! preview)
    {
        auto current = processor.getCurrentModel();
        changed = current != model;
        model = current;

        if (model != nullptr)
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
                    processedPeaks = r->peaks;
                    processedSpectrogram = r->spectrogram;
                    lastRenderSeconds = r->renderSeconds;
                    changed = true;
                }
            }

            auto doc = model->getEdits();
            if (doc != edits) { edits = std::move (doc); replan(); changed = true; }
        }
    }

    const auto* analysis = source != nullptr ? source->analysis.get() : nullptr;
    if (analysis != plannedFor) { replan(); changed = true; }

    if (! preview && ! processor.isARAMode())
        newStatus = "Real-time mode";
    else if (! preview && model == nullptr)
        newStatus = "No take: add the plug-in to a clip/event to edit it with ARA";
    else if (analysis == nullptr)
        newStatus = "Analysing take...";
    else
    {
        int total[4] = {}, active[4] = {};
        for (const auto& p : planned)
        {
            const auto t = (int) p.event.type;
            if (p.event.type != vc::EventType::Click || isShown (p)) ++total[t];
            if (p.active) ++active[t];
        }
        auto count = [&] (int t, const char* name)
        {
            return juce::String (active[t]) + "/" + juce::String (total[t]) + " " + name;
        };
        newStatus = (preview ? "PREVIEW | " : "")
                  + juce::String (analysis->phrases.size()) + " phrases | processed: "
                  + count (0, "breaths") + ", " + count (1, "sibilants") + ", "
                  + count (2, "plosives") + ", " + count (3, "clicks") + " | "
                  + juce::String (analysis->integratedLufs, 1) + " LUFS in";
        if (roomRt60)
            newStatus << (*roomRt60 < 0.2f ? juce::String (" | room: dry")
                                           : " | room RT60 ~" + juce::String (*roomRt60, 1) + " s");
        if (! edits.spectralEdits.empty())
            newStatus << " | " << (int) edits.spectralEdits.size() << " spectral edits";
        if (! preview && model != nullptr && ! model->isUpToDate()) newStatus << " | rendering...";
    }

    juce::String newTiming;
    if (analysis != nullptr && source != nullptr && source->audio != nullptr && ! preview)
    {
        const double seconds = (double) source->audio->numSamples() / source->audio->sampleRate;
        newTiming << "Take " << juce::String (seconds, 1) << " s at " << juce::String (source->audio->sampleRate / 1000.0, 1) << " kHz"
                  << " | loaded and analysed in " << juce::String (source->loadSeconds, 2) << " s"
                  << " | last render " << juce::String (lastRenderSeconds, 2) << " s"
                  << " | latency 0 (ARA renders ahead)";
    }

    if (newStatus != status || newTiming != timing)
    {
        status = newStatus;
        timing = newTiming;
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
juce::Rectangle<float> TakeView::stripArea() const
{
    return { 0.0f, (float) kStripTop, (float) getWidth(), (float) (kStripRows * kRowHeight) };
}

juce::Rectangle<float> TakeView::laneArea() const
{
    return getLocalBounds().toFloat().withTrimmedTop (stripArea().getBottom() + 6.0f).withTrimmedBottom (18.0f);
}

double TakeView::xToSample (float x) const { return viewStart + (double) x / juce::jmax (1, getWidth()) * viewLength; }
float TakeView::sampleToX (double s) const { return (float) ((s - viewStart) / viewLength * getWidth()); }

float TakeView::dbToY (float db) const
{
    const auto laneR = laneArea();
    return juce::jmap (juce::jlimit (-kDbRange, kDbRange, db), kDbRange, -kDbRange, laneR.getY(), laneR.getBottom());
}

float TakeView::yToDb (float y) const
{
    const auto laneR = laneArea();
    return std::round (juce::jmap (y, laneR.getY(), laneR.getBottom(), kDbRange, -kDbRange) * 2.0f) / 2.0f;   // 0.5 dB grid
}

void TakeView::resized() {}

//==============================================================================
bool TakeView::isShown (const vc::cleanup::PlannedEvent& p) const
{
    // Weak click candidates that are not processed stay hidden (there can be
    // many); anything processed or edited by the user is always shown.
    if (p.event.type != vc::EventType::Click) return true;
    return p.active || p.overrideIndex >= 0 || p.event.strength >= 6.0f;
}

juce::Rectangle<float> TakeView::markerBounds (const vc::cleanup::PlannedEvent& p) const
{
    const auto strip = stripArea();
    const float x0 = sampleToX ((double) p.event.start);
    const float x1 = juce::jmax (x0 + 3.0f, sampleToX ((double) p.event.end));
    const float y = strip.getY() + (float) ((int) p.event.type * kRowHeight) + 1.0f;
    return { x0, y, x1 - x0, (float) kRowHeight - 2.0f };
}

int TakeView::eventAt (juce::Point<float> pos) const
{
    if (! stripArea().expanded (0, 2).contains (pos)) return -1;
    int best = -1;
    float bestDist = 5.0f;   // pixels of slack for tiny markers
    for (size_t i = 0; i < planned.size(); ++i)
    {
        if (! isShown (planned[i])) continue;
        const auto r = markerBounds (planned[i]);
        if (pos.y < r.getY() - 1 || pos.y > r.getBottom() + 1) continue;
        const float d = pos.x < r.getX() ? r.getX() - pos.x : (pos.x > r.getRight() ? pos.x - r.getRight() : 0.0f);
        if (d < bestDist) { bestDist = d; best = (int) i; }
    }
    return best;
}

float TakeView::overrideAmount (const vc::cleanup::PlannedEvent& p) const
{
    return p.overrideIndex >= 0 ? edits.eventOverrides[(size_t) p.overrideIndex].amountPercent : 100.0f;
}

juce::String TakeView::describe (const vc::cleanup::PlannedEvent& p) const
{
    const auto& e = p.event;
    const double sr = source != nullptr && source->audio != nullptr ? source->audio->sampleRate : 48000.0;
    juce::String s = juce::String (std::string (vc::toString (e.type))) + " at " + juce::String ((double) e.start / sr, 2) + " s: ";

    const bool bypassed = p.action == vc::EventAction::Bypass;
    switch (e.type)
    {
        case vc::EventType::Breath:
        case vc::EventType::Sibilance:
            s << (p.active ? juce::String (p.amount, 1) + " dB" : juce::String ("unchanged"));
            break;
        case vc::EventType::Plosive:
            s << (p.active ? "high-pass " + juce::String (juce::jlimit (60.0, 300.0, 60.0 + 120.0 * p.amount), 0) + " Hz"
                           : juce::String ("unchanged"));
            break;
        case vc::EventType::Click:
        {
            const float sens = e.context == vc::EventContext::InWord ? edits.cleanup.clickInWordsPercent : edits.cleanup.clickBetweenPercent;
            const float thr = source != nullptr && source->analysis != nullptr
                                ? vc::cleanup::clickThreshold (sens, source->analysis->settings) : 0.0f;
            s << (p.active ? "repaired" : "kept")
              << (e.context == vc::EventContext::InWord ? " (in word, " : " (between phrases, ")
              << "strength " << juce::String (e.strength, 1);
            if (std::isfinite (thr)) s << ", threshold " << juce::String (thr, 1);
            s << ")";
            break;
        }
    }
    if (bypassed) s << " | bypassed";
    else if (p.action == vc::EventAction::Force) s << " | forced";
    if (e.type != vc::EventType::Click && ! juce::approximatelyEqual (overrideAmount (p), 100.0f))
        s << " | amount " << juce::String (overrideAmount (p), 0) << " %";
    return s;
}

//==============================================================================
void TakeView::setEventOverride (const vc::cleanup::PlannedEvent& p, vc::EventAction action, float amountPercent)
{
    amountPercent = juce::jlimit (0.0f, 200.0f, std::round (amountPercent));
    const auto ev = p.event;
    changeEdits ("Edit " + juce::String (std::string (vc::toString (ev.type))).toLowerCase() + " at "
                     + juce::String ((double) ev.start / (source != nullptr && source->audio != nullptr ? source->audio->sampleRate : 48000.0), 2) + " s", 1000 + (std::uint64_t) ev.start, [&] (vc::EditDocument& d)
    {
        const int idx = vc::cleanup::findOverride (ev, d.eventOverrides);
        if (action == vc::EventAction::Auto && juce::approximatelyEqual (amountPercent, 100.0f))
        {
            if (idx >= 0) d.eventOverrides.erase (d.eventOverrides.begin() + idx);
            return;
        }
        const vc::EventOverride o { ev.type, ev.start, ev.end, action, amountPercent };
        if (idx >= 0) d.eventOverrides[(size_t) idx] = o;
        else d.eventOverrides.push_back (o);
    });
}

void TakeView::toggleEvent (const vc::cleanup::PlannedEvent& p)
{
    const float amount = overrideAmount (p);
    if (p.active)
        setEventOverride (p, vc::EventAction::Bypass, amount);
    else if (p.action == vc::EventAction::Bypass)
        setEventOverride (p, vc::EventAction::Auto, amount);
    else if (p.event.type == vc::EventType::Click)
        setEventOverride (p, vc::EventAction::Force, amount);   // below the sensitivity threshold
}

void TakeView::showEventMenu (const vc::cleanup::PlannedEvent& p)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (describe (p));
    const float amount = overrideAmount (p);
    menu.addItem ("Automatic", true, p.action == vc::EventAction::Auto, [this, p, amount] { setEventOverride (p, vc::EventAction::Auto, amount); });
    menu.addItem ("Bypass", true, p.action == vc::EventAction::Bypass, [this, p, amount] { setEventOverride (p, vc::EventAction::Bypass, amount); });
    if (p.event.type == vc::EventType::Click)
        menu.addItem ("Always repair", true, p.action == vc::EventAction::Force, [this, p, amount] { setEventOverride (p, vc::EventAction::Force, amount); });
    else
    {
        juce::PopupMenu amounts;
        for (float a : { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f, 125.0f, 150.0f, 200.0f })
            amounts.addItem (juce::String (a, 0) + " %", true, juce::approximatelyEqual (a, amount),
                             [this, p, a] { setEventOverride (p, p.action, a); });
        menu.addSubMenu ("Amount (wheel: 1 % steps)", amounts);
    }
    menu.addSeparator();
    menu.addItem ("Reset this event", p.overrideIndex >= 0, false, [this, p] { setEventOverride (p, vc::EventAction::Auto, 100.0f); });

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                                  .withTargetScreenArea (localAreaToGlobal (markerBounds (p).toNearestInt())));
}

//==============================================================================
void TakeView::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    const auto laneR = laneArea();
    const auto strip = stripArea();
    const float w = (float) getWidth();

    if (source == nullptr || source->audio == nullptr)
    {
        g.setColour (colours::dimText);
        g.drawText (status, getLocalBounds(), juce::Justification::centred);
        return;
    }

    const double sr = source->audio->sampleRate;
    const auto* analysis = source->analysis.get();

    const bool gainLane = lane == Lane::Gain;

    // Phrases: subtle bands.
    if (gainLane && analysis != nullptr)
    {
        g.setColour (colours::accent.withAlpha (0.06f));
        for (const auto& p : analysis->phrases)
        {
            const float x0 = sampleToX ((double) p.start), x1 = sampleToX ((double) p.end);
            if (x1 >= 0 && x0 <= w)
                g.fillRect (juce::Rectangle<float> (x0, laneR.getY(), x1 - x0, laneR.getHeight()));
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

    // Waveform: original (dim) and processed (bright), from min/max peaks.
    const auto mid = laneR.getCentreY();
    const auto halfH = laneR.getHeight() * 0.48f;
    auto drawPeaks = [&] (const Peaks& peaks, juce::Colour c)
    {
        g.setColour (c);
        for (int px = 0; px < getWidth(); ++px)
        {
            const auto s0 = (std::int64_t) xToSample ((float) px), s1 = (std::int64_t) xToSample ((float) px + 1);
            const auto b0 = (size_t) juce::jmax<std::int64_t> (0, s0 / kPeakBucket);
            const auto b1 = (size_t) juce::jmax<std::int64_t> ((std::int64_t) b0 + 1, s1 / kPeakBucket);
            if (b0 >= peaks.size()) break;

            float lo = 0, hi = 0;
            for (auto b = b0; b < juce::jmin (b1, peaks.size()); ++b) { lo = juce::jmin (lo, peaks[b].first); hi = juce::jmax (hi, peaks[b].second); }
            g.drawVerticalLine (px, mid - juce::jmin (1.0f, hi) * halfH, mid - juce::jmax (-1.0f, lo) * halfH + 1);
        }
    };
    if (gainLane)
    {
        drawPeaks (source->peaks, colours::dimText.withAlpha (0.35f));
        if (processedPeaks != nullptr && processedPeaks->size() == source->peaks.size())
            drawPeaks (*processedPeaks, colours::accent.withAlpha (0.55f));
    }
    else
        paintSpectral (g, laneR);

    // Event strip: one row per type. Solid = processed, outline = bypassed or
    // below threshold; the hovered event is outlined across the lane too.
    g.setColour (colours::background.withAlpha (0.5f));
    g.fillRect (strip);
    for (size_t i = 0; i < planned.size(); ++i)
    {
        const auto& p = planned[i];
        if (! isShown (p)) continue;
        const auto r = markerBounds (p);
        if (r.getRight() < 0 || r.getX() > w) continue;

        const auto c = eventColour (p.event.type);
        if (p.active)
        {
            const float scale = juce::jlimit (0.0f, 2.0f, overrideAmount (p) / 100.0f);
            g.setColour (c.withAlpha (0.45f + 0.25f * scale));
            g.fillRect (r);
        }
        else
        {
            g.setColour (c.withAlpha (0.6f));
            g.drawRect (r, 1.0f);
            if (p.action == vc::EventAction::Bypass)
                g.drawLine (r.getX(), r.getBottom(), r.getRight(), r.getY(), 1.0f);
        }
        if ((int) i == hovered)
        {
            g.setColour (c.withAlpha (gainLane ? 0.12f : 0.6f));
            if (gainLane) g.fillRect (juce::Rectangle<float> (r.getX(), laneR.getY(), r.getWidth(), laneR.getHeight()));
            else g.drawRect (juce::Rectangle<float> (r.getX(), laneR.getY(), r.getWidth(), laneR.getHeight()), 1.0f);
            g.setColour (colours::text);
            g.drawRect (r.expanded (1.0f), 1.0f);
        }
    }

    if (gainLane)
    {
    // 0 dB line.
    g.setColour (colours::outline.brighter (0.2f));
    g.drawHorizontalLine ((int) dbToY (0.0f), 0, w);

    // Overrides: shaded spans behind the curve.
    for (const auto& o : edits.gainOverrides)
    {
        const float x0 = sampleToX ((double) o.start), x1 = sampleToX ((double) o.end());
        g.setColour ((o.locked ? lockedColour : drawnColour).withAlpha (0.12f));
        g.fillRect (juce::Rectangle<float> (x0, laneR.getY(), x1 - x0, laneR.getHeight()));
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
    if (automaticGain != nullptr && ! edits.gainOverrides.empty())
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
        g.fillRect (juce::Rectangle<float> (x0, laneR.getY(), x1 - x0, laneR.getHeight()));
    }

    // dB scale labels.
    g.setColour (colours::dimText);
    for (float db : { -18.0f, -12.0f, -6.0f, 0.0f, 6.0f, 12.0f, 18.0f })
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db) + " dB",
                    juce::Rectangle<float> (w - 52, dbToY (db) - 7, 48, 14), juce::Justification::right);
    }

    // Hover description, just under the strip.
    if (hovered >= 0 && hovered < (int) planned.size())
    {
        const auto& p = planned[(size_t) hovered];
        const auto text = describe (p);
        const juce::Font font (juce::FontOptions (12.0f));
        const float tw = (float) juce::GlyphArrangement::getStringWidthInt (font, text) + 12.0f;
        const auto r = markerBounds (p);
        const float x = juce::jlimit (2.0f, juce::jmax (2.0f, w - tw - 2.0f), r.getX());
        const juce::Rectangle<float> box (x, strip.getBottom() + 4.0f, tw, 18.0f);
        g.setColour (colours::background.withAlpha (0.92f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (eventColour (p.event.type));
        g.drawRoundedRectangle (box, 3.0f, 1.0f);
        g.setColour (colours::text);
        g.setFont (font);
        g.drawText (text, box, juce::Justification::centred);
    }
}

//==============================================================================
void TakeView::mouseMove (const juce::MouseEvent& e)
{
    const int h = eventAt (e.position);
    if (h != hovered) { hovered = h; repaint(); }
    if (lane == Lane::Spectral)
    {
        mousePos = e.position;
        hoveredEdit = h < 0 ? spectralEditAt (e.position) : -1;
        repaint();   // brush cursor follows the mouse
    }
    setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void TakeView::mouseExit (const juce::MouseEvent&)
{
    if (hovered >= 0 || mousePos) { hovered = -1; hoveredEdit = -1; mousePos.reset(); repaint(); }
}

void TakeView::mouseDown (const juce::MouseEvent& e)
{
    if (source == nullptr || (model == nullptr && ! preview)) return;

    if (stripArea().expanded (0, 2).contains (e.position))
    {
        const int idx = eventAt (e.position);
        if (idx >= 0)
        {
            const auto p = planned[(size_t) idx];
            if (e.mods.isPopupMenu()) showEventMenu (p);
            else toggleEvent (p);
        }
        return;
    }

    if (lane == Lane::Spectral)
    {
        if (e.mods.isPopupMenu())
        {
            if (const int idx = spectralEditAt (e.position); idx >= 0) showSpectralMenu (idx);
        }
        else if (tool == Tool::Brush || tool == Tool::Lasso || tool == Tool::Erase)
            tfPoints = { { xToSample (e.position.x), yToHz (e.position.y) } };
        repaint();
        return;
    }

    if (e.mods.isPopupMenu()) return;
    if (tool == Tool::Draw)
        strokePoints = { { (std::int64_t) xToSample ((float) e.x), yToDb ((float) e.y) } };
    else
        dragSpan = std::make_pair (xToSample ((float) e.x), xToSample ((float) e.x));
    repaint();
}

void TakeView::mouseDrag (const juce::MouseEvent& e)
{
    if (! tfPoints.empty())
    {
        tfPoints.push_back ({ xToSample (e.position.x), yToHz (e.position.y) });
        mousePos = e.position;
        repaint();
        return;
    }
    if (tool == Tool::Draw && ! strokePoints.empty())
        strokePoints.emplace_back ((std::int64_t) xToSample ((float) e.x), yToDb ((float) e.y));
    else if (dragSpan)
        dragSpan->second = xToSample ((float) e.x);
    repaint();
}

void TakeView::mouseUp (const juce::MouseEvent&)
{
    if (! tfPoints.empty())
    {
        const auto pts = std::move (tfPoints);
        tfPoints.clear();
        finishSpectralGesture (tool, pts, kBrushRadiusPx);
        repaint();
        return;
    }
    if (source == nullptr || source->analysis == nullptr || (model == nullptr && ! preview)
        || (strokePoints.empty() && ! dragSpan))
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
        changeEdits ("Draw gain", 0, [&] (vc::EditDocument& d) { d.gainOverrides = vc::level::drawOverride (d.gainOverrides, hop, pts); });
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
                changeEdits ("Lock gain", 0, [&] (vc::EditDocument& d) { d.gainOverrides = vc::level::lockRange (d.gainOverrides, *curve, a, b); });
            }
            else if (tool == Tool::Reset)
                changeEdits ("Reset gain", 0, [&] (vc::EditDocument& d) { d.gainOverrides = vc::level::resetRange (d.gainOverrides, hop, a, b); });
        }
    }
    strokePoints.clear();
    dragSpan.reset();
    repaint();
}

void TakeView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! stripArea().expanded (0, 2).contains (e.position))
        zoomToFit();
}

void TakeView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (source == nullptr || source->audio == nullptr) return;

    // Over an event marker: change its amount in 1 % steps (like the knobs).
    const int idx = e.mods.isCommandDown() ? -1 : eventAt (e.position);
    if (idx >= 0 && planned[(size_t) idx].event.type != vc::EventType::Click)
    {
        const int steps = StepKnob::stepsForWheel (wheel, wheelAccumulator);
        if (steps != 0)
        {
            const auto p = planned[(size_t) idx];
            const auto action = p.action == vc::EventAction::Bypass ? vc::EventAction::Auto : p.action;
            setEventOverride (p, action, overrideAmount (p) + (float) steps);
        }
        return;
    }

    // Over a spectral selection: its reduction in 1 dB steps.
    if (lane == Lane::Spectral && ! e.mods.isCommandDown())
    {
        const int edit = spectralEditAt (e.position);
        if (edit >= 0 && edits.spectralEdits[(size_t) edit].action == vc::SpectralAction::Attenuate)
        {
            const int steps = StepKnob::stepsForWheel (wheel, wheelAccumulator);
            if (steps != 0)
                changeEdits ("Spectral selection gain", 2000000 + (std::uint64_t) edit, [edit, steps] (vc::EditDocument& d)
                {
                    if (edit < (int) d.spectralEdits.size())
                    {
                        auto& g = d.spectralEdits[(size_t) edit].gainDb;
                        g = juce::jlimit (-96.0f, 0.0f, std::round (g) + (float) steps);
                    }
                });
            return;
        }
    }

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
//==============================================================================
// Spectral lane

namespace
{
    juce::Colour spectrumColour (float t)
    {
        struct Stop { float at; juce::uint32 argb; };
        static const Stop stops[] = { { 0.0f, 0xff101218 }, { 0.40f, 0xff1d3f5c }, { 0.65f, 0xff2f8f9e },
                                      { 0.85f, 0xffd9c46a }, { 1.0f, 0xfffff6d8 } };
        t = juce::jlimit (0.0f, 1.0f, t);
        for (size_t i = 1; i < std::size (stops); ++i)
            if (t <= stops[i].at)
            {
                const float k = (t - stops[i - 1].at) / (stops[i].at - stops[i - 1].at);
                return juce::Colour (stops[i - 1].argb).interpolatedWith (juce::Colour (stops[i].argb), k);
            }
        return juce::Colour (stops[std::size (stops) - 1].argb);
    }

    const juce::Colour attenuateColour  { 0xffe0a458 };
    const juce::Colour interpolateColour { 0xff7ee0c3 };

    constexpr double kSpecMinHz = 40.0;
}

void TakeView::setLane (Lane l)
{
    lane = l;
    tool = l == Lane::Gain ? Tool::Draw : Tool::Brush;
    tfPoints.clear();
    strokePoints.clear();
    dragSpan.reset();
    hoveredEdit = -1;
    repaint();
}

double TakeView::nyquist() const
{
    return source != nullptr && source->audio != nullptr ? source->audio->sampleRate * 0.5 : 24000.0;
}

double TakeView::yToHz (float y) const
{
    const auto r = laneArea();
    const double t = juce::jlimit (0.0, 1.0, (double) (r.getBottom() - y) / juce::jmax (1.0f, r.getHeight()));
    return kSpecMinHz * std::pow (nyquist() / kSpecMinHz, t);
}

float TakeView::hzToY (double hz) const
{
    const auto r = laneArea();
    const double t = std::log (juce::jmax (1e-3, hz) / kSpecMinHz) / std::log (nyquist() / kSpecMinHz);
    return r.getBottom() - (float) t * r.getHeight();
}

void TakeView::rebuildSpectrumImage (juce::Rectangle<int> area)
{
    const auto spec = showProcessed && processedSpectrogram != nullptr ? processedSpectrogram
                                                                        : (source != nullptr ? source->spectrogram : nullptr);
    const SpecKey key { spec.get(), viewStart, viewLength, area.getWidth(), area.getHeight() };
    if (key == specKey && specImage.isValid()) return;
    specKey = key;
    if (spec == nullptr || spec->numFrames == 0 || area.isEmpty()) { specImage = {}; return; }

    specImage = juce::Image (juce::Image::RGB, area.getWidth(), area.getHeight(), false);
    juce::Image::BitmapData bits (specImage, juce::Image::BitmapData::writeOnly);

    // Row of the spectrogram for each pixel row (top = Nyquist).
    std::vector<int> rowOf ((size_t) area.getHeight());
    for (int y = 0; y < area.getHeight(); ++y)
        rowOf[(size_t) y] = juce::jlimit (0, spec->rows - 1, (int) spec->hzToRow (yToHz ((float) (area.getY() + y) + 0.5f)));

    const auto hop = (double) spec->grid.hop;
    for (int x = 0; x < area.getWidth(); ++x)
    {
        auto f0 = (std::int64_t) std::floor (xToSample ((float) x) / hop + 0.5);
        auto f1 = (std::int64_t) std::floor (xToSample ((float) x + 1) / hop + 0.5);
        f1 = juce::jmax (f1, f0 + 1);
        const auto stride = juce::jmax<std::int64_t> (1, (f1 - f0) / 8);   // bounded work per column when zoomed out
        for (int y = 0; y < area.getHeight(); ++y)
        {
            int v = 0;
            for (auto f = f0; f < f1; f += stride)
                if (f >= 0 && f < spec->numFrames) v = juce::jmax (v, (int) spec->at (f, rowOf[(size_t) y]));
            // Show -90..-10 dBFS across the colour map.
            const float db = (float) v / 255.0f * 100.0f - 100.0f;
            bits.setPixelColour (x, y, spectrumColour ((db + 90.0f) / 80.0f));
        }
    }
}

void TakeView::paintSpectral (juce::Graphics& g, juce::Rectangle<float> area)
{
    rebuildSpectrumImage (area.toNearestInt());
    if (specImage.isValid())
        g.drawImageAt (specImage, area.toNearestInt().getX(), area.toNearestInt().getY());
    else
    {
        g.setColour (colours::dimText);
        g.drawText ("Computing spectrogram...", area, juce::Justification::centred);
    }

    // Selections.
    const auto grid = vc::spectral::gridFor (source->audio->sampleRate);
    g.saveState();
    g.reduceClipRegion (area.toNearestInt());
    for (size_t i = 0; i < edits.spectralEdits.size(); ++i)
    {
        const auto& e = edits.spectralEdits[i];
        if ((int) e.fftSize != grid.fftSize) continue;
        const auto c = e.action == vc::SpectralAction::Attenuate ? attenuateColour : interpolateColour;
        g.setColour (c.withAlpha ((int) i == hoveredEdit ? 0.4f : 0.18f));
        for (const auto& cell : e.cells)
        {
            const float x0 = sampleToX ((double) cell.frame * grid.hop - grid.hop * 0.5);
            const float x1 = sampleToX ((double) cell.frame * grid.hop + grid.hop * 0.5);
            if (x1 < 0 || x0 > area.getRight()) continue;
            const float yTop = hzToY (grid.binHz (cell.bin1 - 0.5));
            const float yBot = hzToY (grid.binHz (juce::jmax (0.25, cell.bin0 - 0.5)));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x0, yTop, juce::jmax (x0 + 1.0f, x1), yBot));
        }
    }

    // Gesture in progress.
    if (! tfPoints.empty())
    {
        juce::Path p;
        for (size_t i = 0; i < tfPoints.size(); ++i)
        {
            const juce::Point<float> pt (sampleToX (tfPoints[i].sample), hzToY (tfPoints[i].hz));
            if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
        }
        const auto c = tool == Tool::Erase ? colours::dimText
                     : (newAction == vc::SpectralAction::Attenuate ? attenuateColour : interpolateColour);
        if (tool == Tool::Lasso)
        {
            p.closeSubPath();
            g.setColour (c.withAlpha (0.2f));
            g.fillPath (p);
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (1.5f));
        }
        else
        {
            g.setColour (c.withAlpha (0.45f));
            g.strokePath (p, juce::PathStrokeType (kBrushRadiusPx * 2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    // Brush cursor.
    if (mousePos && (tool == Tool::Brush || tool == Tool::Erase) && area.contains (*mousePos))
    {
        g.setColour (colours::text.withAlpha (0.8f));
        g.drawEllipse (juce::Rectangle<float> (kBrushRadiusPx * 2, kBrushRadiusPx * 2).withCentre (*mousePos), 1.0f);
    }
    g.restoreState();

    // Frequency labels.
    g.setFont (juce::FontOptions (11.0f));
    for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
    {
        if (hz >= nyquist()) break;
        const float y = hzToY (hz);
        g.setColour (colours::text.withAlpha (0.15f));
        g.drawHorizontalLine ((int) y, area.getX(), area.getRight() - 46);
        g.setColour (colours::text.withAlpha (0.75f));
        g.drawText (hz >= 1000 ? juce::String (hz / 1000, 0) + "k" : juce::String (hz, 0),
                    juce::Rectangle<float> (area.getRight() - 44, y - 7, 40, 14), juce::Justification::right);
    }
    g.setColour (colours::text.withAlpha (0.75f));
    g.drawText (showProcessed ? "PROCESSED" : "ORIGINAL", juce::Rectangle<float> (area.getX() + 6, area.getY() + 4, 90, 14),
                juce::Justification::left);

    // Hovered selection description.
    if (hoveredEdit >= 0 && hoveredEdit < (int) edits.spectralEdits.size() && mousePos && tfPoints.empty())
    {
        const auto& e = edits.spectralEdits[(size_t) hoveredEdit];
        const juce::String text = e.action == vc::SpectralAction::Attenuate
                                    ? "Attenuate " + juce::String (e.gainDb, 0) + " dB (wheel: 1 dB, right-click: options)"
                                    : juce::String ("Interpolate from surrounding audio (right-click: options)");
        const juce::Font font (juce::FontOptions (12.0f));
        const float tw = (float) juce::GlyphArrangement::getStringWidthInt (font, text) + 12.0f;
        const auto box = juce::Rectangle<float> (tw, 18.0f).withPosition (juce::jlimit (area.getX(), juce::jmax (area.getX(), area.getRight() - tw), mousePos->x + 12),
                                                                          juce::jlimit (area.getY(), area.getBottom() - 18, mousePos->y + 14));
        g.setColour (colours::background.withAlpha (0.92f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (colours::text);
        g.setFont (font);
        g.drawText (text, box, juce::Justification::centred);
    }
}

int TakeView::spectralEditAt (juce::Point<float> pos) const
{
    if (source == nullptr || source->audio == nullptr || ! laneArea().contains (pos)) return -1;
    const auto grid = vc::spectral::gridFor (source->audio->sampleRate);
    const auto frame = (std::int32_t) std::floor (xToSample (pos.x) / grid.hop + 0.5);
    const int bin = (int) std::round (grid.hzToBin (yToHz (pos.y)));
    for (int i = (int) edits.spectralEdits.size(); --i >= 0;)   // topmost (latest) first
    {
        const auto& e = edits.spectralEdits[(size_t) i];
        if ((int) e.fftSize == grid.fftSize && vc::spectral::containsCell (e.cells, frame, bin)) return i;
    }
    return -1;
}

void TakeView::showSpectralMenu (int editIndex)
{
    const auto& e = edits.spectralEdits[(size_t) editIndex];
    auto setEdit = [this, editIndex] (std::function<void (vc::SpectralEdit&)> fn)
    {
        changeEdits ("Edit spectral selection", 0, [editIndex, fn] (vc::EditDocument& d)
        {
            if (editIndex < (int) d.spectralEdits.size()) fn (d.spectralEdits[(size_t) editIndex]);
        });
    };

    juce::PopupMenu menu;
    menu.addSectionHeader ("Spectral selection");
    menu.addItem ("Attenuate", true, e.action == vc::SpectralAction::Attenuate,
                  [setEdit] { setEdit ([] (vc::SpectralEdit& x) { x.action = vc::SpectralAction::Attenuate; }); });
    menu.addItem ("Interpolate", true, e.action == vc::SpectralAction::Interpolate,
                  [setEdit] { setEdit ([] (vc::SpectralEdit& x) { x.action = vc::SpectralAction::Interpolate; }); });
    juce::PopupMenu amounts;
    for (float db : { -6.0f, -12.0f, -18.0f, -24.0f, -36.0f, -48.0f, -96.0f })
        amounts.addItem (juce::String (db, 0) + " dB", true, juce::approximatelyEqual (db, e.gainDb),
                         [setEdit, db] { setEdit ([db] (vc::SpectralEdit& x) { x.action = vc::SpectralAction::Attenuate; x.gainDb = db; }); });
    menu.addSubMenu ("Attenuation (wheel: 1 dB steps)", amounts);
    menu.addSeparator();
    menu.addItem ("Delete selection", [this, editIndex]
    {
        hoveredEdit = -1;
        changeEdits ("Delete spectral selection", 0, [editIndex] (vc::EditDocument& d)
        {
            if (editIndex < (int) d.spectralEdits.size()) d.spectralEdits.erase (d.spectralEdits.begin() + editIndex);
        });
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void TakeView::finishSpectralGesture (Tool gestureTool, const std::vector<vc::spectral::TFPoint>& points, float radiusPx)
{
    if (source == nullptr || source->audio == nullptr || points.empty()) return;
    const auto grid = vc::spectral::gridFor (source->audio->sampleRate);
    const auto length = (std::int64_t) source->audio->numSamples();

    std::vector<vc::SpectralSpan> cells;
    if (gestureTool == Tool::Lasso)
        cells = vc::spectral::cellsFromPolygon (points, grid, length);
    else
    {
        const double samplesPerPx = viewLength / juce::jmax (1, getWidth());
        const double octavesPerPx = std::log2 (nyquist() / kSpecMinHz) / juce::jmax (1.0f, laneArea().getHeight());
        cells = vc::spectral::cellsFromBrush (points, radiusPx * samplesPerPx, radiusPx * octavesPerPx, grid, length);
    }
    if (cells.empty()) return;

    if (gestureTool == Tool::Erase)
    {
        changeEdits ("Erase spectral selection", 0, [&cells] (vc::EditDocument& d) { vc::spectral::eraseCells (d.spectralEdits, cells); });
        return;
    }

    vc::SpectralEdit e;
    e.action = newAction;
    e.gainDb = newGainDb;
    e.fftSize = (std::uint32_t) grid.fftSize;
    e.cells = std::move (cells);
    changeEdits ("Add spectral selection", 0, [&e] (vc::EditDocument& d) { d.spectralEdits.push_back (e); });
}

void TakeView::addSpectralSelectionForPreview (Tool gestureTool, const std::vector<vc::spectral::TFPoint>& points, float radiusPx)
{
    finishSpectralGesture (gestureTool, points, radiusPx);
}
} // namespace vocal
