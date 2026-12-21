#pragma once

// Aliasing spectrogram: time across, frequency up (linear, so folded aliases show as lines running the wrong way).

#include "Look.h"
#include <vector>

namespace dd::ui
{
class Spectrogram : public juce::Component
{
public:
    void setData (const std::vector<float>& db, int frames, int bins, double sampleRate, double seconds)
    {
        fs = sampleRate; secs = seconds;
        if (frames <= 0 || bins <= 0) { image = {}; repaint(); return; }
        image = juce::Image (juce::Image::RGB, frames, bins, false);
        juce::Image::BitmapData bd (image, juce::Image::BitmapData::writeOnly);
        for (int f = 0; f < frames; ++f)
            for (int b = 0; b < bins; ++b)
            {
                const float v = db[(size_t) f * (size_t) bins + (size_t) b];
                bd.setPixelColour (f, bins - 1 - b, colourFor (v));
            }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace colours;
        g.setColour (panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
        g.setColour (text);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText ("Chirp spectrogram (the rising line is the tone; anything else is harmonics, and lines going down are aliases)",
                    12, 6, getWidth() - 24, 18, juce::Justification::centredLeft);
        auto area = getLocalBounds().withTrimmedLeft (48).withTrimmedRight (60).withTrimmedTop (30).withTrimmedBottom (22);
        if (image.isNull())
        {
            g.setColour (dim);
            g.drawText ("Run the aliasing test to see the spectrogram", area, juce::Justification::centred);
            return;
        }
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        g.drawImage (image, area.toFloat());

        g.setFont (juce::FontOptions (10.5f));
        g.setColour (dim);
        for (double f = 0; f <= fs / 2; f += (fs / 2 > 30000 ? 10000.0 : 5000.0))
        {
            const int y = area.getBottom() - (int) (f / (fs / 2) * area.getHeight());
            g.drawText (juce::String (f / 1000.0, 0) + "k", 0, y - 7, area.getX() - 6, 14, juce::Justification::centredRight);
        }
        for (double t = 0; t <= secs + 1e-6; t += 1.0)
        {
            const int x = area.getX() + (int) (t / secs * area.getWidth());
            g.drawText (juce::String (t, 0) + " s", x - 20, area.getBottom() + 3, 40, 14, juce::Justification::centredTop);
        }
        // colour scale
        auto bar = juce::Rectangle<int> (area.getRight() + 14, area.getY(), 12, area.getHeight());
        for (int y = 0; y < bar.getHeight(); ++y)
        {
            const float v = -160.0f + 160.0f * (1.0f - (float) y / (float) bar.getHeight());
            g.setColour (colourFor (v));
            g.fillRect (bar.getX(), bar.getY() + y, bar.getWidth(), 1);
        }
        g.setColour (dim);
        g.drawText ("0", bar.getRight() + 2, bar.getY() - 2, 30, 12, juce::Justification::centredLeft);
        g.drawText ("-160", bar.getRight() + 2, bar.getBottom() - 10, 30, 12, juce::Justification::centredLeft);
    }

private:
    static juce::Colour colourFor (float db)
    {
        const float t = juce::jlimit (0.0f, 1.0f, (db + 160.0f) / 160.0f);
        // dark blue -> cyan -> yellow -> white
        if (t < 0.35f) return juce::Colour (0xff0d0e12).interpolatedWith (juce::Colour (0xff1b3a8a), t / 0.35f);
        if (t < 0.65f) return juce::Colour (0xff1b3a8a).interpolatedWith (colours::accent, (t - 0.35f) / 0.3f);
        if (t < 0.9f)  return colours::accent.interpolatedWith (colours::yellow, (t - 0.65f) / 0.25f);
        return colours::yellow.interpolatedWith (juce::Colours::white, (t - 0.9f) / 0.1f);
    }

    juce::Image image;
    double fs = 48000, secs = 4;
};

} // namespace dd::ui
