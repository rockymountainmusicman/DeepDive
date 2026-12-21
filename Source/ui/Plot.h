#pragma once

// A general chart: log or linear X, any number of curves, held "ghost" curves, markers and a hover readout.
// Drag up/down to move the Y range, mouse wheel to zoom it, double-click to reset.

#include "Look.h"
#include <vector>
#include <cmath>

namespace dd::ui
{
class Plot : public juce::Component
{
public:
    enum class Style { Line, Bars, Points };

    struct Series
    {
        std::vector<double> x, y;
        juce::Colour colour = colours::accent;
        juce::String label;
        float width = 1.7f;
        bool dashed = false;
        Style style = Style::Line;
        std::vector<double> alpha;      // optional per-point opacity 0..1 (live coherence)
    };

    struct Marker { double x; juce::String label; juce::Colour colour = colours::dim; };

    void setTitle (const juce::String& t) { title = t; repaint(); }
    void setNote (const juce::String& t) { note = t; repaint(); }

    void setAxes (bool logarithmicX, double xMin, double xMax, double yMin, double yMax, juce::String xUnitText, juce::String yUnitText)
    {
        logX = logarithmicX; x0 = xMin; x1 = xMax;
        defY0 = yMin; defY1 = yMax;
        if (! userZoomed) { y0 = yMin; y1 = yMax; }
        xUnit = std::move (xUnitText); yUnit = std::move (yUnitText);
        repaint();
    }
    void resetZoom() { userZoomed = false; y0 = defY0; y1 = defY1; repaint(); }

    void setSeries (std::vector<Series> s) { series = std::move (s); repaint(); }
    void setGhosts (std::vector<Series> s) { ghosts = std::move (s); repaint(); }
    void setMarkers (std::vector<Marker> m) { markers = std::move (m); repaint(); }
    void setXLabels (std::vector<std::pair<double, juce::String>> l) { customX = std::move (l); repaint(); }
    const std::vector<Series>& getSeries() const { return series; }

    void paint (juce::Graphics& g) override
    {
        using namespace colours;
        g.setColour (panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
        const auto area = plotArea();

        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.setColour (text);
        g.drawText (title, 12, 6, getWidth() - 24, 18, juce::Justification::centredLeft);
        if (note.isNotEmpty())
        {
            g.setFont (juce::FontOptions (11.5f));
            g.setColour (dim);
            g.drawText (note, 12, 6, getWidth() - 24, 18, juce::Justification::centredRight);
        }

        // grid
        g.setFont (juce::FontOptions (10.5f));
        for (double yt : yTicks())
        {
            const float yy = (float) toY (yt, area);
            g.setColour (grid);
            g.drawHorizontalLine ((int) yy, (float) area.getX(), (float) area.getRight());
            g.setColour (dim);
            g.drawText (formatY (yt), 0, (int) yy - 7, area.getX() - 6, 14, juce::Justification::centredRight);
        }
        for (auto& [xt, lab] : xTicks())
        {
            const float xx = (float) toX (xt, area);
            g.setColour (grid);
            g.drawVerticalLine ((int) xx, (float) area.getY(), (float) area.getBottom());
            g.setColour (dim);
            g.drawText (lab, (int) xx - 30, area.getBottom() + 3, 60, 14, juce::Justification::centredTop);
        }
        g.setColour (dim);
        g.drawText (yUnit, 2, area.getY() - 18, area.getX(), 14, juce::Justification::centredLeft);
        g.drawText (xUnit, area.getRight() - 60, area.getBottom() + 3, 60, 14, juce::Justification::centredRight);

        // zero line for dB plots
        if (y0 < 0 && y1 > 0)
        {
            g.setColour (juce::Colour (0x33ffffff));
            g.drawHorizontalLine ((int) toY (0, area), (float) area.getX(), (float) area.getRight());
        }

        g.saveState();
        g.reduceClipRegion (area);
        for (auto& m : markers)
        {
            const float xx = (float) toX (m.x, area);
            g.setColour (m.colour.withAlpha (0.5f));
            const float dashes[] = { 3.0f, 3.0f };
            g.drawDashedLine (juce::Line<float> (xx, (float) area.getY(), xx, (float) area.getBottom()), dashes, 2, 1.0f);
            g.setColour (m.colour);
            g.drawText (m.label, (int) xx + 3, area.getY() + 2, 60, 12, juce::Justification::centredLeft);
        }
        for (auto& s : ghosts) drawSeries (g, s, area, 0.35f);
        for (auto& s : series) drawSeries (g, s, area, 1.0f);
        g.restoreState();

        // legend
        float lx = (float) area.getRight() - 6;
        g.setFont (juce::FontOptions (11.0f));
        int shown = 0;
        for (auto it = series.rbegin(); it != series.rend() && shown < 10; ++it)
        {
            if (it->label.isEmpty()) continue;
            const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), it->label) + 18.0f;
            lx -= w;
            g.setColour (it->colour);
            g.fillRect (lx, (float) area.getY() + 8.0f, 10.0f, 3.0f);
            g.setColour (text.withAlpha (0.85f));
            g.drawText (it->label, (int) lx + 13, area.getY() + 2, (int) w, 14, juce::Justification::centredLeft);
            ++shown;
        }

        // hover readout
        if (hover && ! series.empty() && area.contains (hoverPos))
        {
            const double hx = fromX (hoverPos.x, area);
            g.setColour (juce::Colour (0x55ffffff));
            g.drawVerticalLine (hoverPos.x, (float) area.getY(), (float) area.getBottom());
            juce::String txt = formatX (hx);
            int lines = 0;
            for (auto& s : series)
            {
                const double v = valueAt (s, hx);
                if (! std::isfinite (v)) continue;
                txt << "\n" << (s.label.isNotEmpty() ? s.label + ": " : juce::String()) << formatY (v, true);
                if (++lines >= 6) break;
            }
            g.setFont (juce::FontOptions (11.5f));
            auto box = juce::Rectangle<int> (hoverPos.x + 10, area.getY() + 22, 150, 16 + 14 * lines);
            if (box.getRight() > area.getRight()) box.setX (hoverPos.x - 160);
            g.setColour (raised.withAlpha (0.92f));
            g.fillRoundedRectangle (box.toFloat(), 4.0f);
            g.setColour (text);
            g.drawFittedText (txt, box.reduced (6, 3), juce::Justification::topLeft, 8);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override { hover = true; hoverPos = e.getPosition(); repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override { dragStartY0 = y0; dragStartY1 = y1; dragStart = e.getPosition(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto area = plotArea();
        const double per = (dragStartY1 - dragStartY0) / juce::jmax (1, area.getHeight());
        const double dy = (e.getPosition().y - dragStart.y) * per;
        y0 = dragStartY0 + dy; y1 = dragStartY1 + dy;
        userZoomed = true;
        hoverPos = e.getPosition();
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { resetZoom(); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const auto area = plotArea();
        const double centre = fromY (e.getPosition().y, area);
        const double k = std::pow (0.85, w.deltaY * 4.0);
        y0 = centre + (y0 - centre) * k;
        y1 = centre + (y1 - centre) * k;
        userZoomed = true;
        repaint();
    }

    // log-frequency ticks
    static std::vector<std::pair<double, juce::String>> frequencyTicks (double lo, double hi)
    {
        std::vector<std::pair<double, juce::String>> t;
        for (double f : { 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0, 50000.0 })
            if (f >= lo && f <= hi) t.push_back ({ f, f >= 1000 ? juce::String (f / 1000.0, 0) + "k" : juce::String ((int) f) });
        return t;
    }

private:
    juce::Rectangle<int> plotArea() const { return getLocalBounds().withTrimmedLeft (48).withTrimmedRight (12).withTrimmedTop (30).withTrimmedBottom (22); }

    double toX (double x, juce::Rectangle<int> a) const
    {
        const double t = logX ? (std::log (juce::jmax (x, 1e-9)) - std::log (x0)) / (std::log (x1) - std::log (x0)) : (x - x0) / (x1 - x0);
        return a.getX() + t * a.getWidth();
    }
    double fromX (int px, juce::Rectangle<int> a) const
    {
        const double t = (px - a.getX()) / (double) juce::jmax (1, a.getWidth());
        return logX ? std::exp (std::log (x0) + t * (std::log (x1) - std::log (x0))) : x0 + t * (x1 - x0);
    }
    double toY (double y, juce::Rectangle<int> a) const { return a.getY() + (1.0 - (y - y0) / (y1 - y0)) * a.getHeight(); }
    double fromY (int py, juce::Rectangle<int> a) const { return y0 + (1.0 - (py - a.getY()) / (double) juce::jmax (1, a.getHeight())) * (y1 - y0); }

    std::vector<double> yTicks() const
    {
        const double range = y1 - y0;
        double step = 1;
        for (double s : { 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 3.0, 6.0, 10.0, 12.0, 20.0, 30.0, 45.0, 60.0, 90.0, 120.0, 200.0, 500.0, 1000.0, 2000.0 })
            if (range / s <= 9) { step = s; break; }
        std::vector<double> t;
        for (double v = std::ceil (y0 / step) * step; v <= y1 + 1e-9; v += step) t.push_back (std::abs (v) < 1e-9 ? 0.0 : v);
        return t;
    }

    std::vector<std::pair<double, juce::String>> xTicks() const
    {
        if (! customX.empty()) return customX;
        if (logX) return frequencyTicks (x0, x1);
        const double range = x1 - x0;
        double step = 1;
        for (double s : { 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 250.0, 500.0, 1000.0, 2000.0, 5000.0 })
            if (range / s <= 10) { step = s; break; }
        std::vector<std::pair<double, juce::String>> t;
        for (double v = std::ceil (x0 / step) * step; v <= x1 + 1e-9; v += step) t.push_back ({ v, juce::String (v, step < 1 ? 1 : 0) });
        return t;
    }

    juce::String formatY (double v, bool withUnit = false) const
    {
        const auto s = std::abs (y1 - y0) < 2 ? juce::String (v, 3) : (std::abs (y1 - y0) < 20 ? juce::String (v, 2) : juce::String (v, 1));
        return withUnit ? s + " " + yUnit : s;
    }
    juce::String formatX (double v) const
    {
        if (logX) return v >= 1000 ? juce::String (v / 1000.0, 2) + " kHz" : juce::String (v, 1) + " Hz";
        return juce::String (v, 2) + " " + xUnit;
    }

    static double valueAt (const Series& s, double x)
    {
        if (s.x.size() < 2) return s.y.empty() ? NAN : s.y[0];
        auto it = std::lower_bound (s.x.begin(), s.x.end(), x);
        if (it == s.x.begin()) return s.y.front();
        if (it == s.x.end()) return s.y.back();
        const size_t i = (size_t) (it - s.x.begin());
        if (s.style == Style::Bars || s.style == Style::Points)
            return (x - s.x[i - 1] < s.x[i] - x) ? s.y[i - 1] : s.y[i];
        const double t = (x - s.x[i - 1]) / (s.x[i] - s.x[i - 1]);
        return s.y[i - 1] + t * (s.y[i] - s.y[i - 1]);
    }

    void drawSeries (juce::Graphics& g, const Series& s, juce::Rectangle<int> a, float opacity) const
    {
        const size_t n = std::min (s.x.size(), s.y.size());
        if (s.style == Style::Bars)
        {
            const float bw = juce::jmax (3.0f, (float) a.getWidth() / (float) juce::jmax<size_t> (1, n) * 0.6f);
            const float base = (float) toY (juce::jlimit (y0, y1, y0 < 0 && y1 > 0 ? 0.0 : y0), a);
            for (size_t i = 0; i < n; ++i)
            {
                if (! std::isfinite (s.y[i])) continue;
                const float xx = (float) toX (s.x[i], a), yy = (float) toY (s.y[i], a);
                g.setColour (s.colour.withMultipliedAlpha (opacity));
                g.fillRect (juce::Rectangle<float> (xx - bw / 2, juce::jmin (yy, base), bw, std::abs (base - yy)));
            }
            return;
        }
        if (s.style == Style::Points)
        {
            for (size_t i = 0; i < n; ++i)
            {
                if (! std::isfinite (s.y[i])) continue;
                g.setColour (s.colour.withMultipliedAlpha (opacity));
                g.fillEllipse ((float) toX (s.x[i], a) - 3.5f, (float) toY (s.y[i], a) - 3.5f, 7.0f, 7.0f);
            }
            if (n < 2) return;
        }
        if (! s.alpha.empty())
        {
            // per-segment opacity
            for (size_t i = 1; i < n; ++i)
            {
                if (! std::isfinite (s.y[i]) || ! std::isfinite (s.y[i - 1])) continue;
                const float al = (float) juce::jlimit (0.08, 1.0, i < s.alpha.size() ? s.alpha[i] : 1.0);
                g.setColour (s.colour.withMultipliedAlpha (opacity * al));
                g.drawLine ((float) toX (s.x[i - 1], a), (float) toY (s.y[i - 1], a), (float) toX (s.x[i], a), (float) toY (s.y[i], a), s.width);
            }
            return;
        }
        juce::Path p;
        bool pen = false;
        const double big = 1e6;
        for (size_t i = 0; i < n; ++i)
        {
            if (! std::isfinite (s.y[i])) { pen = false; continue; }
            const float xx = (float) toX (s.x[i], a);
            const float yy = (float) juce::jlimit (-big, big, toY (s.y[i], a));
            if (! pen) p.startNewSubPath (xx, yy); else p.lineTo (xx, yy);
            pen = true;
        }
        g.setColour (s.colour.withMultipliedAlpha (opacity));
        juce::PathStrokeType stroke (s.width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        if (s.dashed)
        {
            juce::Path dashed;
            const float d[] = { 5.0f, 4.0f };
            stroke.createDashedStroke (dashed, p, d, 2);
            g.fillPath (dashed);
        }
        else g.strokePath (p, stroke);
    }

    juce::String title, note, xUnit, yUnit;
    bool logX = true;
    double x0 = 10, x1 = 24000, y0 = -60, y1 = 12, defY0 = -60, defY1 = 12, dragStartY0 = 0, dragStartY1 = 0;
    bool userZoomed = false, hover = false;
    juce::Point<int> hoverPos, dragStart;
    std::vector<Series> series, ghosts;
    std::vector<Marker> markers;
    std::vector<std::pair<double, juce::String>> customX;
};

} // namespace dd::ui
