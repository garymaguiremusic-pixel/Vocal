#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace vocal
{
namespace colours
{
    inline const juce::Colour background { 0xff15171c };
    inline const juce::Colour panel      { 0xff1e2128 };
    inline const juce::Colour outline    { 0xff2c313a };
    inline const juce::Colour text       { 0xffd8dce3 };
    inline const juce::Colour dimText    { 0xff8a919e };
    inline const juce::Colour accent     { 0xff4fb3bf };
    inline const juce::Colour warning    { 0xffe0a458 };
}

class VocalLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    VocalLookAndFeel()
    {
        setColour (juce::Slider::textBoxTextColourId, colours::text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Label::textColourId, colours::text);
        setColour (juce::ResizableWindow::backgroundColourId, colours::background);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider&) override
    {
        const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (4.0f);
        const auto radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
        const auto centre = bounds.getCentre();
        const auto line = juce::jmax (2.0f, radius * 0.12f);
        const auto angle = startAngle + pos * (endAngle - startAngle);

        juce::Path track;
        track.addCentredArc (centre.x, centre.y, radius - line, radius - line, 0.0f, startAngle, endAngle, true);
        g.setColour (colours::outline);
        g.strokePath (track, juce::PathStrokeType (line, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        juce::Path value;
        value.addCentredArc (centre.x, centre.y, radius - line, radius - line, 0.0f, startAngle, angle, true);
        g.setColour (colours::accent);
        g.strokePath (value, juce::PathStrokeType (line, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const auto knobR = radius - line * 2.2f;
        g.setColour (colours::panel.brighter (0.15f));
        g.fillEllipse (juce::Rectangle<float> (knobR * 2, knobR * 2).withCentre (centre));

        const juce::Point<float> tip (centre.x + (knobR - line) * std::sin (angle),
                                      centre.y - (knobR - line) * std::cos (angle));
        g.setColour (colours::text);
        g.drawLine ({ centre.getPointOnCircumference (knobR * 0.3f, angle), tip }, line * 0.8f);
    }

    /** Knob value boxes shrink their text with the knob, so values like
        "-18 LUFS" fit at the smallest window size. */
    juce::Font getLabelFont (juce::Label& label) override
    {
        if (dynamic_cast<juce::Slider*> (label.getParentComponent()) != nullptr && label.getWidth() > 0)
            return juce::Font (juce::FontOptions (juce::jlimit (10.0f, 15.0f, (float) label.getWidth() / 5.0f)));
        return juce::LookAndFeel_V4::getLabelFont (label);
    }
};
} // namespace vocal
