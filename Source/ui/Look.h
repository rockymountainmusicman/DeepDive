#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace dd::ui
{
namespace colours
{
    const juce::Colour background { 0xff0d0e12 };
    const juce::Colour panel      { 0xff15161b };
    const juce::Colour raised     { 0xff1d1e25 };
    const juce::Colour grid       { 0xff262730 };
    const juce::Colour text       { 0xffe6e6ea };
    const juce::Colour dim        { 0xff8b8b96 };
    const juce::Colour accent     { 0xff5fd4ff };   // DeepDive cyan
    const juce::Colour orange     { 0xffffb35f };
    const juce::Colour green      { 0xff5fe08a };
    const juce::Colour yellow     { 0xffffc34d };
    const juce::Colour red        { 0xffff5f6d };
    const juce::Colour violet     { 0xffb48cff };

    // a palette for overlaid curves (parameter sweeps, held curves)
    inline juce::Colour series (int i, int n)
    {
        if (n <= 1) return accent;
        const float t = (float) i / (float) (n - 1);
        return juce::Colour::fromHSV (0.55f - 0.55f * t, 0.65f, 1.0f, 1.0f);
    }
}

class Look : public juce::LookAndFeel_V4
{
public:
    Look()
    {
        using namespace colours;
        setColour (juce::ResizableWindow::backgroundColourId, background);
        setColour (juce::TextButton::buttonColourId, raised);
        setColour (juce::TextButton::buttonOnColourId, accent.withAlpha (0.85f));
        setColour (juce::TextButton::textColourOffId, text);
        setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        setColour (juce::ComboBox::backgroundColourId, raised);
        setColour (juce::ComboBox::outlineColourId, juce::Colour (0x22ffffff));
        setColour (juce::ComboBox::textColourId, text);
        setColour (juce::ComboBox::arrowColourId, accent);
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff1b1c22));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.35f));
        setColour (juce::PopupMenu::textColourId, text);
        setColour (juce::Label::textColourId, text);
        setColour (juce::Slider::textBoxTextColourId, text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colour (0x22ffffff));
        setColour (juce::Slider::textBoxBackgroundColourId, raised);
        setColour (juce::Slider::thumbColourId, accent);
        setColour (juce::Slider::trackColourId, accent.withAlpha (0.6f));
        setColour (juce::Slider::backgroundColourId, grid);
        setColour (juce::ToggleButton::tickColourId, accent);
        setColour (juce::ToggleButton::textColourId, text);
        setColour (juce::ToggleButton::tickDisabledColourId, dim);
        setColour (juce::ScrollBar::thumbColourId, juce::Colour (0x44ffffff));
        setColour (juce::ProgressBar::foregroundColourId, accent);
        setColour (juce::ProgressBar::backgroundColourId, raised);
        setColour (juce::AlertWindow::backgroundColourId, panel);
        setColour (juce::AlertWindow::textColourId, text);
        setColour (juce::TooltipWindow::backgroundColourId, raised);
        setColour (juce::TooltipWindow::textColourId, text);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bg, bool over, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        auto c = b.getToggleState() ? findColour (juce::TextButton::buttonOnColourId) : bg;
        if (over) c = c.brighter (0.08f);
        if (down) c = c.darker (0.1f);
        g.setColour (c);
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (juce::Colour (0x18ffffff));
        g.drawRoundedRectangle (r, 5.0f, 1.0f);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return juce::Font (juce::FontOptions (juce::jmin (14.0f, (float) h * 0.55f))); }
};

} // namespace dd::ui
