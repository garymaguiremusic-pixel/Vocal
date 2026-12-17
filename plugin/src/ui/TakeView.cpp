#include "TakeView.h"
#include "LookAndFeel.h"
#include "StepKnob.h"

#include "../ara/Renderer.h"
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
    }
    replan();
    repaint();
}

void TakeView::replan()
{
    const auto* analysis = source != nullptr ? source->analysis.get() : nullptr;
    plannedFor = analysis;
    planned = analysis != nullptr ? vc::cleanup::plan (*analysis, edits) : std::vector<vc::cleanup::PlannedEvent> {};
    if (hovered >= (int) planned.size()) hovered = -1;
}

void TakeView::changeEdits (const std::function<void (vc::EditDocument&)>& change)
{
    if (preview)
    {
        change (edits);
        renderPreview();
        return;
    }
    processor.editCurrent (change);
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
        if (! preview && model != nullptr && ! model->isUpToDate()) newStatus << " | rendering...";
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
    changeEdits ([&] (vc::EditDocument& d)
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
    const auto lane = laneArea();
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

    // Waveform: original (dim) and processed (bright), from min/max peaks.
    const auto mid = lane.getCentreY();
    const auto halfH = lane.getHeight() * 0.48f;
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
    drawPeaks (source->peaks, colours::dimText.withAlpha (0.35f));
    if (processedPeaks != nullptr && processedPeaks->size() == source->peaks.size())
        drawPeaks (*processedPeaks, colours::accent.withAlpha (0.55f));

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
            g.setColour (c.withAlpha (0.12f));
            g.fillRect (juce::Rectangle<float> (r.getX(), lane.getY(), r.getWidth(), lane.getHeight()));
            g.setColour (colours::text);
            g.drawRect (r.expanded (1.0f), 1.0f);
        }
    }

    // 0 dB line.
    g.setColour (colours::outline.brighter (0.2f));
    g.drawHorizontalLine ((int) dbToY (0.0f), 0, w);

    // Overrides: shaded spans behind the curve.
    for (const auto& o : edits.gainOverrides)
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
        g.fillRect (juce::Rectangle<float> (x0, lane.getY(), x1 - x0, lane.getHeight()));
    }

    // dB scale labels.
    g.setColour (colours::dimText);
    for (float db : { -18.0f, -12.0f, -6.0f, 0.0f, 6.0f, 12.0f, 18.0f })
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db) + " dB",
                    juce::Rectangle<float> (w - 52, dbToY (db) - 7, 48, 14), juce::Justification::right);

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
    setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void TakeView::mouseExit (const juce::MouseEvent&)
{
    if (hovered >= 0) { hovered = -1; repaint(); }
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

    if (e.mods.isPopupMenu()) return;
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
        changeEdits ([&] (vc::EditDocument& d) { d.gainOverrides = vc::level::drawOverride (d.gainOverrides, hop, pts); });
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
                changeEdits ([&] (vc::EditDocument& d) { d.gainOverrides = vc::level::lockRange (d.gainOverrides, *curve, a, b); });
            }
            else if (tool == Tool::Reset)
                changeEdits ([&] (vc::EditDocument& d) { d.gainOverrides = vc::level::resetRange (d.gainOverrides, hop, a, b); });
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
