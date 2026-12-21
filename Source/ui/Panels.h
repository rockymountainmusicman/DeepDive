#pragma once

// Small display pieces: the readout panel beside each chart, the Checkup list and the performance table.

#include "Look.h"
#include "../engine/Checkup.h"

namespace dd::ui
{
// Key figures, one per line: big value, small caption.
class InfoPanel : public juce::Component
{
public:
    struct Row { juce::String value, caption; juce::Colour colour = colours::text; };

    void setRows (std::vector<Row> r) { rows = std::move (r); repaint(); }
    void setHeading (const juce::String& h) { heading = h; repaint(); }

    void paint (juce::Graphics& g) override
    {
        using namespace colours;
        g.setColour (panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
        int y = 10;
        if (heading.isNotEmpty())
        {
            g.setColour (accent);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText (heading.toUpperCase(), 12, y, getWidth() - 24, 16, juce::Justification::centredLeft);
            y += 24;
        }
        if (rows.empty())
        {
            g.setColour (dim);
            g.setFont (juce::FontOptions (12.5f));
            g.drawFittedText ("Press Run (or turn on Auto) to measure.", 12, y, getWidth() - 24, 40, juce::Justification::topLeft, 3);
            return;
        }
        for (auto& r : rows)
        {
            if (y > getHeight() - 30) break;
            g.setColour (r.colour);
            g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
            g.drawText (r.value, 12, y, getWidth() - 24, 22, juce::Justification::centredLeft);
            g.setColour (dim);
            g.setFont (juce::FontOptions (11.5f));
            g.drawText (r.caption, 12, y + 21, getWidth() - 24, 14, juce::Justification::centredLeft);
            y += 44;
        }
    }

private:
    juce::String heading;
    std::vector<Row> rows;
};

inline juce::Colour statusColour (Status s)
{
    switch (s) { case Status::Pass: return colours::green; case Status::Warn: return colours::yellow; case Status::Fail: return colours::red; case Status::Info: return colours::accent; }
    return colours::dim;
}

// The Checkup results as cards.
class CheckupList : public juce::Component
{
public:
    void setResult (const CheckupResult& r) { result = r; has = true; setSize (getWidth(), heightFor (getWidth())); repaint(); }
    void clear() { has = false; result = {}; repaint(); }

    int heightFor (int w) const
    {
        juce::ignoreUnused (w);
        return has ? 70 + (int) result.items.size() * 62 : 200;
    }

    void paint (juce::Graphics& g) override
    {
        using namespace colours;
        if (! has)
        {
            g.setColour (dim);
            g.setFont (juce::FontOptions (14.0f));
            g.drawFittedText ("The Checkup runs 14 tests on the loaded plugin: NaNs and runaway output, denormals, DC, reset, block-size "
                              "independence, latency report, tail, state recall, sample rates, automation, knob sweeps, CPU and loudness. "
                              "Press Run.", getLocalBounds().reduced (20), juce::Justification::topLeft, 6);
            return;
        }
        const int fails = result.count (Status::Fail), warns = result.count (Status::Warn), passes = result.count (Status::Pass);
        g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
        g.setColour (fails ? red : (warns ? yellow : green));
        g.drawText (fails ? "Problems found" : (warns ? "Passed, with warnings" : "All clear"), 16, 10, getWidth() - 32, 26, juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (12.5f));
        g.setColour (dim);
        g.drawText (juce::String (passes) + " pass   " + juce::String (warns) + " warn   " + juce::String (fails) + " fail",
                    16, 36, getWidth() - 32, 18, juce::Justification::centredLeft);

        int y = 66;
        for (auto& it : result.items)
        {
            auto card = juce::Rectangle<int> (10, y, getWidth() - 20, 56);
            g.setColour (panel);
            g.fillRoundedRectangle (card.toFloat(), 6.0f);
            const auto c = statusColour (it.status);
            g.setColour (c);
            g.fillRoundedRectangle (card.removeFromLeft (5).toFloat(), 2.0f);
            card.removeFromLeft (8);
            auto top = card.removeFromTop (28);
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (juce::String (statusName (it.status)).toUpperCase(), top.removeFromLeft (44), juce::Justification::centredLeft);
            g.setColour (text);
            g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
            g.drawText (it.title, top.removeFromLeft (150), juce::Justification::centredLeft);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (it.value, top.reduced (8, 0), juce::Justification::centredRight);
            g.setColour (dim);
            g.setFont (juce::FontOptions (12.0f));
            g.drawFittedText (it.detail, card.reduced (0, 0).withTrimmedRight (10), juce::Justification::topLeft, 2);
            y += 62;
        }
    }

private:
    CheckupResult result;
    bool has = false;
};

} // namespace dd::ui
