#include "PluginEditor.h"
#include "ui/Plot.h"
#include "ui/Spectrogram.h"
#include "ui/Panels.h"

using namespace dd;
using namespace dd::ui;

namespace dd::ui
{
//==================================================================================================================
// Shared bits
//==================================================================================================================
class ModeBar : public juce::Component
{
public:
    ModeBar (juce::StringArray names, int group)
    {
        for (int i = 0; i < names.size(); ++i)
        {
            auto* b = buttons.add (new juce::TextButton (names[i]));
            b->setClickingTogglesState (true);
            b->setRadioGroupId (group);
            b->onClick = [this, i] { if (buttons[i]->getToggleState() && selected != i) { selected = i; if (onChange) onChange (i); } };
            addAndMakeVisible (b);
        }
        buttons[0]->setToggleState (true, juce::dontSendNotification);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        int total = 0;
        for (auto* b : buttons) total += b->getBestWidthForHeight (r.getHeight()) + 14;
        for (auto* b : buttons)
        {
            const int w = juce::jmin (r.getWidth(), b->getBestWidthForHeight (r.getHeight()) + 14);
            b->setBounds (r.removeFromLeft (w));
            r.removeFromLeft (4);
        }
    }
    int preferredWidth (int h) const { int t = 0; for (auto* b : buttons) t += b->getBestWidthForHeight (h) + 18; return t; }
    int get() const { return selected; }
    void set (int i) { if (juce::isPositiveAndBelow (i, buttons.size())) { selected = i; buttons[i]->setToggleState (true, juce::dontSendNotification); } }
    std::function<void (int)> onChange;

private:
    juce::OwnedArray<juce::TextButton> buttons;
    int selected = 0;
};

inline juce::String dbStr (double v, int places = 1) { return std::isfinite (v) && v > -199 ? juce::String (v, places) + " dB" : juce::String ("-inf dB"); }
inline juce::String num (double v, int places = 1, const char* unit = "") { return std::isfinite (v) ? (places == 0 ? juce::String (juce::roundToInt (v)) : juce::String (v, places)) + unit : juce::String ("-"); }

// a range that fits the data, in nice steps
inline std::pair<double, double> fitRange (const std::vector<std::vector<double>>& sets, double minSpan, double step, double clampLo = -300, double clampHi = 300)
{
    double lo = 1e9, hi = -1e9;
    for (auto& s : sets) for (double v : s) if (std::isfinite (v) && v > clampLo && v < clampHi) { lo = std::min (lo, v); hi = std::max (hi, v); }
    if (lo > hi) return { -minSpan / 2, minSpan / 2 };
    lo = std::floor ((lo - step * 0.5) / step) * step;
    hi = std::ceil ((hi + step * 0.5) / step) * step;
    if (hi - lo < minSpan) { const double c = 0.5 * (hi + lo); lo = std::floor ((c - minSpan / 2) / step) * step; hi = lo + minSpan; }
    return { lo, hi };
}

class PluginWindow : public juce::DocumentWindow
{
public:
    PluginWindow (juce::AudioPluginInstance& p, std::function<void()> closed)
        : DocumentWindow (p.getName(), colours::panel, DocumentWindow::closeButton), onClosed (std::move (closed))
    {
        juce::AudioProcessorEditor* ed = p.createEditorIfNeeded();
        if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (p);
        setContentOwned (ed, true);
        setUsingNativeTitleBar (true);
        setResizable (ed->isResizable(), false);
        setAlwaysOnTop (true);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }
    ~PluginWindow() override { clearContentComponent(); }
    void closeButtonPressed() override { if (onClosed) juce::MessageManager::callAsync (onClosed); }

private:
    std::function<void()> onClosed;
};

//==================================================================================================================
// Tabs
//==================================================================================================================
struct Tab : public juce::Component
{
    explicit Tab (DeepDiveEditor& e) : ed (e) {}
    virtual juce::String tabName() const = 0;
    virtual void run() = 0;
    virtual bool autoRunnable() const { return true; }
    virtual void fillReport (Report&) const {}
    virtual void pluginChanged() {}
    virtual void shown() {}
    DeepDiveEditor& ed;
};

// layout helper: a control row on top, chart on the left, info panel on the right
static void layoutStandard (juce::Rectangle<int> r, juce::Component& controls, juce::Component& chart, juce::Component& info, int infoWidth = 230)
{
    controls.setBounds (r.removeFromTop (30));
    r.removeFromTop (8);
    info.setBounds (r.removeFromRight (infoWidth));
    r.removeFromRight (8);
    chart.setBounds (r);
}

//------------------------------------------------------------------------------------------------------------------
struct LinearTab : public Tab
{
    explicit LinearTab (DeepDiveEditor& e) : Tab (e)
    {
        addAndMakeVisible (controls);
        controls.addAndMakeVisible (modes);
        modes.onChange = [this] (int) { plot.resetZoom(); refresh(); };
        controls.addAndMakeVisible (alignBox);
        alignBox.addItemList ({ "Phase: after host delay compensation", "Phase: impulse peak removed", "Phase: raw" }, 1);
        alignBox.setSelectedId (1, juce::dontSendNotification);
        alignBox.setTooltip ("Which delay to take out of the phase curve");
        alignBox.onChange = [this] { if (! res.empty()) run(); };
        controls.addAndMakeVisible (sweepBox);
        sweepBox.setTooltip ("Measure several times while one parameter steps through its range");
        sweepBox.onChange = [this] { if (sweepBox.getSelectedId() > 1 && ! ed.isBusy()) run(); };
        controls.addAndMakeVisible (stepsBox);
        for (int i = 2; i <= 9; ++i) stepsBox.addItem (juce::String (i) + " steps", i);
        stepsBox.setSelectedId (5, juce::dontSendNotification);
        controls.addAndMakeVisible (holdButton);
        holdButton.setTooltip ("Keep the current curves as faint references");
        holdButton.onClick = [this] { held.insert (held.end(), res.begin(), res.end()); refresh(); };
        controls.addAndMakeVisible (clearButton);
        clearButton.onClick = [this] { held.clear(); refresh(); };
        addAndMakeVisible (plot);
        addAndMakeVisible (info);
        info.setHeading ("Linear");
        pluginChanged();
        refresh();
    }

    juce::String tabName() const override { return "Linear"; }

    void pluginChanged() override
    {
        sweepBox.clear (juce::dontSendNotification);
        sweepBox.addItem ("No parameter sweep", 1);
        if (auto* dut = ed.proc.getProbeDut())
            for (int i = 0; i < juce::jmin (400, dut->numParameters()); ++i)
                sweepBox.addItem ("Sweep: " + juce::String (dut->parameterName (i)), i + 2);
        sweepBox.setSelectedId (1, juce::dontSendNotification);
        res.clear(); labels.clear(); held.clear();
        refresh();
    }

    void resized() override
    {
        layoutStandard (getLocalBounds(), controls, plot, info);
        auto r = controls.getLocalBounds();
        modes.setBounds (r.removeFromLeft (modes.preferredWidth (30)));
        r.removeFromLeft (10);
        clearButton.setBounds (r.removeFromRight (60));
        r.removeFromRight (4);
        holdButton.setBounds (r.removeFromRight (60));
        r.removeFromRight (10);
        stepsBox.setBounds (r.removeFromRight (90));
        r.removeFromRight (4);
        sweepBox.setBounds (r.removeFromRight (juce::jmin (220, r.getWidth() / 2)));
        r.removeFromRight (10);
        alignBox.setBounds (r);
    }

    void run() override
    {
        LinearSettings s;
        s.levelDb = ed.levelDb();
        s.feed = ed.feed();
        s.view = ed.view();
        s.align = (LinearSettings::Align) (alignBox.getSelectedId() - 1);
        const int param = sweepBox.getSelectedId() - 2;
        const int steps = stepsBox.getSelectedId();
        juce::Component::SafePointer<LinearTab> self (this);
        ed.launch ("Linear sweep", [s, param, steps, self] (Context& ctx, PluginDut& dut) -> std::function<void()>
        {
            std::vector<LinearResult> out;
            std::vector<juce::String> labs;
            if (param >= 0 && param < dut.numParameters())
            {
                const float orig = dut.getParameter (param);
                for (int i = 0; i < steps && ! ctx.cancelled(); ++i)
                {
                    const float v = (float) i / (float) (steps - 1);
                    dut.setParameter (param, v);
                    dut.prepare (ctx.sampleRate, ctx.blockSize, ctx.channels);
                    runThrough (dut, makeBuffer (ctx.channels, (size_t) (ctx.sampleRate * 0.2)), ctx.blockSize);   // let smoothing settle
                    auto c2 = ctx;
                    c2.progress = [&ctx, i, steps] (float p) { ctx.report (((float) i + p) / (float) steps); };
                    out.push_back (measureLinear (dut, c2, s));
                    labs.push_back (juce::String (dut.parameterText (param, v)));
                }
                dut.setParameter (param, orig);
            }
            else
            {
                out.push_back (measureLinear (dut, ctx, s));
                labs.push_back ({});
            }
            return [self, out, labs]
            {
                if (self == nullptr) return;
                self->res = out; self->labels = labs;
                self->refresh();
            };
        });
    }

    void refresh()
    {
        const double fs = ed.sampleRate();
        const int mode = modes.get();
        std::vector<Plot::Series> series, ghosts;
        const int n = (int) res.size();
        bool ok = false;
        juce::String err;
        for (auto& r : res) { if (r.ok) ok = true; else err = r.error; }

        auto seriesFor = [&] (const LinearResult& r, juce::Colour c, const juce::String& lab, bool ghost)
        {
            std::vector<Plot::Series> out;
            if (! r.ok) return out;
            Plot::Series s;
            s.colour = c; s.label = ghost ? juce::String() : lab;
            if (mode <= 2) { s.x = r.freq; s.y = mode == 0 ? r.magDb : (mode == 1 ? r.phaseDeg : r.groupDelayMs); out.push_back (s); }
            else if (mode == 3 || mode == 4)
            {
                const auto& v = mode == 3 ? r.impulse : r.step;
                for (size_t i = 0; i < v.size(); ++i) { s.x.push_back (((double) i - r.impulseZero) / r.sampleRate * 1000.0); s.y.push_back (v[i]); }
                out.push_back (s);
            }
            else
            {
                s.x = r.freq; s.y = r.thdDb; s.label = ghost ? "" : (lab.isNotEmpty() ? lab : juce::String ("THD"));
                out.push_back (s);
                if (n == 1 && ! ghost)
                {
                    const juce::Colour hc[] = { colours::green, colours::yellow, colours::violet, colours::orange };
                    for (int k = 0; k < 4; ++k)
                    {
                        Plot::Series h; h.x = r.freq; h.y = r.harmonicDb[k]; h.colour = hc[k]; h.label = "H" + juce::String (k + 2); h.dashed = true; h.width = 1.2f;
                        out.push_back (h);
                    }
                }
            }
            return out;
        };

        for (int i = 0; i < n; ++i)
        {
            auto ss = seriesFor (res[(size_t) i], n > 1 ? colours::series (i, n) : (mode == 5 ? colours::red : colours::accent), labels[(size_t) i], false);
            series.insert (series.end(), ss.begin(), ss.end());
        }
        for (auto& h : held) { auto ss = seriesFor (h, colours::dim, {}, true); ghosts.insert (ghosts.end(), ss.begin(), ss.end()); }

        std::vector<std::vector<double>> ys;
        for (auto& s : series) ys.push_back (s.y);
        static const char* titles[] = { "Magnitude", "Phase", "Group delay", "Impulse response", "Step response", "Distortion vs frequency (one sweep)" };
        plot.setTitle (titles[mode]);
        plot.setNote (! ok && err.isNotEmpty() ? err : juce::String ("Level ") + juce::String (ed.levelDb(), 1) + " dBFS · " + feedName (ed.feed()) + " in · " + viewName (ed.view()) + " out");
        plot.setXLabels ({});
        if (mode == 0) { auto [lo, hi] = fitRange (ys, 24, 6, -200); plot.setAxes (true, 10, fs * 0.5, juce::jmax (lo, -150.0), hi, "Hz", "dB"); }
        else if (mode == 1) plot.setAxes (true, 10, fs * 0.5, -180, 180, "Hz", "deg");
        else if (mode == 2) { auto [lo, hi] = fitRange (ys, 1.0, 0.5, -1000, 1000); plot.setAxes (true, 10, fs * 0.5, juce::jmin (lo, 0.0), hi, "Hz", "ms"); }
        else if (mode == 3 || mode == 4)
        {
            double lat = 0; for (auto& r : res) if (r.ok) lat = std::max (lat, r.measuredLatency);
            const double x1 = lat / fs * 1000.0 + (mode == 3 ? 10.0 : 40.0);
            auto [lo, hi] = fitRange (ys, 0.2, 0.1);
            plot.setAxes (false, -2.0, x1, lo, hi, "ms", "");
        }
        else plot.setAxes (true, 10, fs * 0.5, -140, 0, "Hz", "dBc");
        plot.setSeries (std::move (series));
        plot.setGhosts (std::move (ghosts));

        // readout (first result)
        std::vector<InfoPanel::Row> rows;
        if (! res.empty() && res[0].ok)
        {
            const auto& r = res[0];
            rows.push_back ({ dbStr (r.gainAt1kDb, 2), "gain at 1 kHz" });
            double lo3 = kNaN, hi3 = kNaN, mn = 1e9, mx = -1e9, gdMax = 0, thdMax = -300;
            for (size_t i = 0; i < r.freq.size(); ++i)
            {
                const double f = r.freq[i];
                if (f >= 20 && f <= 20000) { mn = std::min (mn, r.magDb[i]); mx = std::max (mx, r.magDb[i]); gdMax = std::max (gdMax, r.groupDelayMs[i]); }
                if (f >= 20 && f <= 20000 && std::isfinite (r.thdDb[i])) thdMax = std::max (thdMax, r.thdDb[i]);
            }
            for (size_t i = 0; i < r.freq.size(); ++i) if (r.freq[i] < 1000 && r.magDb[i] < r.gainAt1kDb - 3) lo3 = r.freq[i];
            for (size_t i = r.freq.size(); i-- > 0;) if (r.freq[i] > 1000 && r.magDb[i] < r.gainAt1kDb - 3) hi3 = r.freq[i];
            rows.push_back ({ num (mx - mn, 2, " dB"), "deviation 20 Hz - 20 kHz" });
            rows.push_back ({ (std::isfinite (lo3) ? num (lo3, 0, " Hz") : juce::String ("-")) + "  /  " + (std::isfinite (hi3) ? num (hi3 / 1000.0, 2, " kHz") : juce::String ("-")),
                              "-3 dB points (re 1 kHz)" });
            const bool latOk = r.reportedLatency >= r.onsetSamples - 1.5 && r.reportedLatency <= r.measuredLatency + 1.5;
            rows.push_back ({ num (r.measuredLatency, 1, " smp") + "  (" + num (r.measuredLatency / fs * 1000.0, 2, " ms") + ")", "measured latency (impulse peak)" });
            rows.push_back ({ juce::String (r.reportedLatency) + " smp", latOk ? "reported latency: matches" : "reported latency: DOESN'T MATCH",
                              latOk ? colours::green : colours::red });
            rows.push_back ({ num (gdMax, 2, " ms"), "max group delay 20 Hz - 20 kHz" });
            rows.push_back ({ thdMax > -299 ? dbStr (thdMax) : juce::String ("-"), "worst THD in the sweep" });
        }
        info.setRows (rows);
    }

    void fillReport (Report& rep) const override { if (! res.empty() && res[0].ok) rep.linear = res[0]; }

    juce::Component controls;
    ModeBar modes { { "Magnitude", "Phase", "Group delay", "Impulse", "Step", "Distortion" }, 101 };
    juce::ComboBox alignBox, sweepBox, stepsBox;
    juce::TextButton holdButton { "Hold" }, clearButton { "Clear" };
    Plot plot;
    InfoPanel info;
    std::vector<LinearResult> res, held;
    std::vector<juce::String> labels;
};

//------------------------------------------------------------------------------------------------------------------
struct HarmonicsTab : public Tab
{
    explicit HarmonicsTab (DeepDiveEditor& e) : Tab (e)
    {
        addAndMakeVisible (controls);
        controls.addAndMakeVisible (modes);
        modes.onChange = [this] (int m) { plot.resetZoom(); if ((m >= 2 && (m == 2 ? sweepF.empty() : sweepL.empty())) || (m < 2 && ! tone.ok)) run(); else refresh(); };
        controls.addAndMakeVisible (freq);
        freq.setSliderStyle (juce::Slider::LinearBar);
        freq.setRange (20.0, 20000.0, 1.0);
        freq.setSkewFactorFromMidPoint (1000.0);
        freq.setValue (1000.0, juce::dontSendNotification);
        freq.setTextValueSuffix (" Hz");
        freq.setTooltip ("Test frequency");
        freq.onDragEnd = [this] { if (modes.get() != 2) run(); };
        addAndMakeVisible (plot);
        addAndMakeVisible (info);
        info.setHeading ("Harmonics");
        refresh();
    }

    juce::String tabName() const override { return "Harmonics"; }
    void pluginChanged() override { tone = {}; sweepF.clear(); sweepL.clear(); imdS = {}; imdC = {}; refresh(); }

    void resized() override
    {
        layoutStandard (getLocalBounds(), controls, plot, info);
        auto r = controls.getLocalBounds();
        modes.setBounds (r.removeFromLeft (modes.preferredWidth (30)));
        r.removeFromLeft (12);
        freq.setBounds (r.removeFromLeft (juce::jmin (260, r.getWidth())));
    }

    void run() override
    {
        const int mode = modes.get();
        ToneSettings s;
        s.freq = freq.getValue(); s.levelDb = ed.levelDb(); s.feed = ed.feed(); s.view = ed.view();
        juce::Component::SafePointer<HarmonicsTab> self (this);
        if (mode < 2)
        {
            ed.launch ("Harmonics", [s, self] (Context& ctx, PluginDut& dut) -> std::function<void()>
            {
                auto t = measureTone (dut, ctx, s);
                ctx.report (0.5f);
                auto a = measureImdSmpte (dut, ctx, s.levelDb, s.feed, s.view);
                ImdResult b;
                if (ctx.sampleRate / 2 > 21500) b = measureImdCcif (dut, ctx, s.levelDb, s.feed, s.view);
                return [self, t, a, b] { if (self) { self->tone = t; self->imdS = a; self->imdC = b; self->refresh(); } };
            });
        }
        else if (mode == 2)
        {
            ed.launch ("THD vs frequency", [s, self] (Context& ctx, PluginDut& dut) -> std::function<void()>
            {
                std::vector<ToneResult> out;
                std::vector<double> fr;
                for (double f = 20.0; f <= std::min (20000.0, ctx.sampleRate * 0.45); f *= std::pow (2.0, 1.0 / 3.0)) fr.push_back (f);
                for (size_t i = 0; i < fr.size() && ! ctx.cancelled(); ++i)
                {
                    auto ts = s; ts.freq = fr[i]; ts.fftSize = 16384; ts.settleSeconds = 0.15;
                    out.push_back (measureTone (dut, ctx, ts));
                    ctx.report ((float) (i + 1) / (float) fr.size());
                }
                return [self, out] { if (self) { self->sweepF = out; self->refresh(); } };
            });
        }
        else
        {
            ed.launch ("THD vs level", [s, self] (Context& ctx, PluginDut& dut) -> std::function<void()>
            {
                std::vector<ToneResult> out;
                const int steps = 25;
                for (int i = 0; i < steps && ! ctx.cancelled(); ++i)
                {
                    auto ts = s; ts.levelDb = -60.0 + 3.0 * i; ts.fftSize = 16384; ts.settleSeconds = 0.2;
                    out.push_back (measureTone (dut, ctx, ts));
                    ctx.report ((float) (i + 1) / (float) steps);
                }
                return [self, out] { if (self) { self->sweepL = out; self->refresh(); } };
            });
        }
    }

    void refresh()
    {
        const double fs = ed.sampleRate();
        const int mode = modes.get();
        std::vector<Plot::Series> series;
        std::vector<Plot::Marker> markers;
        plot.setXLabels ({});
        if (mode == 0)
        {
            plot.setTitle ("Output spectrum");
            Plot::Series s;
            if (tone.ok) for (size_t i = 1; i < tone.spectrumDb.size(); ++i) { s.x.push_back ((double) i * tone.binHz); s.y.push_back (tone.spectrumDb[i]); }
            s.width = 1.2f;
            series.push_back (s);
            if (tone.ok)
                for (int k = 2; k <= 10; ++k) if (tone.freq * k < fs / 2) markers.push_back ({ tone.freq * k, "H" + juce::String (k) });
            plot.setAxes (true, 10, fs / 2, -180, 6, "Hz", "dBFS");
        }
        else if (mode == 1)
        {
            plot.setTitle ("Harmonics (relative to the fundamental)");
            Plot::Series even, odd;
            even.style = odd.style = Plot::Style::Bars;
            even.colour = colours::green; odd.colour = colours::orange;
            even.label = "even"; odd.label = "odd";
            std::vector<std::pair<double, juce::String>> labs;
            if (tone.ok)
                for (size_t k = 0; k < tone.harmonicDbc.size(); ++k)
                {
                    const int h = (int) k + 2;
                    auto& dst = (h % 2 == 0) ? even : odd;
                    dst.x.push_back (h); dst.y.push_back (std::isfinite (tone.harmonicDbc[k]) ? tone.harmonicDbc[k] : kNaN);
                    labs.push_back ({ (double) h, "H" + juce::String (h) });
                }
            series.push_back (even); series.push_back (odd);
            plot.setXLabels (labs);
            plot.setAxes (false, 1.3, 11.7, -160, 0, "", "dBc");
        }
        else
        {
            const auto& sw = mode == 2 ? sweepF : sweepL;
            plot.setTitle (mode == 2 ? "THD vs frequency" : "THD vs level");
            Plot::Series thd, thdn, h2, h3;
            thd.colour = colours::red; thd.label = "THD";
            thdn.colour = colours::accent; thdn.label = "THD+N";
            h2.colour = colours::green; h2.label = "H2"; h2.dashed = true; h2.width = 1.2f;
            h3.colour = colours::yellow; h3.label = "H3"; h3.dashed = true; h3.width = 1.2f;
            for (auto& t : sw)
            {
                if (! t.ok) continue;
                const double x = mode == 2 ? t.freq : t.levelDb;
                thd.x.push_back (x); thd.y.push_back (t.thdDb);
                thdn.x.push_back (x); thdn.y.push_back (t.thdnDb);
                h2.x.push_back (x); h2.y.push_back (t.harmonicDbc.size() > 0 ? t.harmonicDbc[0] : kNaN);
                h3.x.push_back (x); h3.y.push_back (t.harmonicDbc.size() > 1 ? t.harmonicDbc[1] : kNaN);
            }
            series = { thdn, thd, h2, h3 };
            if (mode == 2) plot.setAxes (true, 20, 20000, -160, 0, "Hz", "dBc");
            else plot.setAxes (false, -60, 12, -160, 0, "dBFS in", "dBc");
        }
        plot.setNote (tone.ok || mode >= 2 ? juce::String ("Level ") + juce::String (ed.levelDb(), 1) + " dBFS" : tone.error);
        plot.setSeries (std::move (series));
        plot.setMarkers (std::move (markers));

        std::vector<InfoPanel::Row> rows;
        if (tone.ok && mode < 2)
        {
            rows.push_back ({ num (tone.thdPct, tone.thdPct < 0.01 ? 5 : 3, " %"), "THD  (" + dbStr (tone.thdDb) + ")" });
            rows.push_back ({ num (tone.thdnPct, tone.thdnPct < 0.01 ? 5 : 3, " %"), "THD+N  (" + dbStr (tone.thdnDb) + ")" });
            rows.push_back ({ dbStr (tone.evenDbc - tone.oddDbc), tone.evenDbc > tone.oddDbc ? "even over odd (tube-like)" : "odd over even (tape/transistor-like)" });
            rows.push_back ({ dbStr (tone.aliasDbc) + "c", "aliasing", tone.aliasDbc > -80 ? colours::yellow : colours::text });
            rows.push_back ({ dbStr (tone.noiseDbc) + "c", "noise" });
            rows.push_back ({ dbStr (tone.gainDb, 2), "gain at " + num (tone.freq, 0, " Hz") });
            if (imdS.ok) rows.push_back ({ num (imdS.imdPct, 4, " %"), "IMD SMPTE (60 Hz + 7 kHz)" });
            if (imdC.ok) rows.push_back ({ num (imdC.imdPct, 4, " %"), "IMD CCIF (19 + 20 kHz)" });
        }
        else if (mode >= 2)
        {
            const auto& sw = mode == 2 ? sweepF : sweepL;
            double worst = -300, at = 0;
            for (auto& t : sw) if (t.ok && t.thdDb > worst) { worst = t.thdDb; at = mode == 2 ? t.freq : t.levelDb; }
            if (worst > -299) rows.push_back ({ dbStr (worst), "worst THD, at " + (mode == 2 ? num (at, 0, " Hz") : num (at, 0, " dBFS")) });
        }
        info.setRows (rows);
    }

    void fillReport (Report& rep) const override
    {
        if (tone.ok) rep.tone = tone;
        if (imdS.ok) rep.imdSmpte = imdS;
        if (imdC.ok) rep.imdCcif = imdC;
    }

    juce::Component controls;
    ModeBar modes { { "Spectrum", "Harmonics", "THD vs frequency", "THD vs level" }, 102 };
    juce::Slider freq;
    Plot plot;
    InfoPanel info;
    ToneResult tone;
    ImdResult imdS, imdC;
    std::vector<ToneResult> sweepF, sweepL;
};

//------------------------------------------------------------------------------------------------------------------
struct DynamicsTab : public Tab
{
    explicit DynamicsTab (DeepDiveEditor& e) : Tab (e)
    {
        addAndMakeVisible (controls);
        controls.addAndMakeVisible (modes);
        modes.onChange = [this] (int m) { plot.resetZoom(); if ((m == 2 && ! ball.ok) || (m < 2 && ! stat.ok)) run(); else refresh(); };
        for (auto* s : { &lowLevel, &highLevel })
        {
            controls.addAndMakeVisible (*s);
            s->setSliderStyle (juce::Slider::LinearBar);
            s->setRange (-80.0, 6.0, 1.0);
            s->setTextValueSuffix (" dB");
            s->onDragEnd = [this] { if (modes.get() == 2) run(); };
        }
        lowLevel.setValue (-40.0, juce::dontSendNotification);
        highLevel.setValue (-10.0, juce::dontSendNotification);
        lowLevel.setTooltip ("Attack/release test: level before and after the step");
        highLevel.setTooltip ("Attack/release test: level of the step");
        controls.addAndMakeVisible (upDown);
        upDown.setToggleState (true, juce::dontSendNotification);
        upDown.setTooltip ("Also measure on the way back down: shows hysteresis (gates) and program dependence");
        addAndMakeVisible (plot);
        addAndMakeVisible (info);
        info.setHeading ("Dynamics");
        refresh();
    }

    juce::String tabName() const override { return "Dynamics"; }
    void pluginChanged() override { stat = {}; ball = {}; refresh(); }

    void resized() override
    {
        layoutStandard (getLocalBounds(), controls, plot, info);
        auto r = controls.getLocalBounds();
        modes.setBounds (r.removeFromLeft (modes.preferredWidth (30)));
        r.removeFromLeft (12);
        upDown.setBounds (r.removeFromLeft (150));
        r.removeFromLeft (8);
        lowLevel.setBounds (r.removeFromLeft (120));
        r.removeFromLeft (4);
        highLevel.setBounds (r.removeFromLeft (120));
    }

    void run() override
    {
        juce::Component::SafePointer<DynamicsTab> self (this);
        if (modes.get() < 2)
        {
            StaticSettings s; s.feed = ed.feed(); s.view = ed.view(); s.upAndDown = upDown.getToggleState();
            ed.launch ("Static curve", [s, self] (Context& ctx, PluginDut& dut) -> std::function<void()>
            {
                auto r = measureStatic (dut, ctx, s);
                return [self, r] { if (self) { self->stat = r; self->refresh(); } };
            });
        }
        else
        {
            BallisticsSettings s; s.feed = ed.feed(); s.view = ed.view();
            s.lowDb = lowLevel.getValue(); s.highDb = highLevel.getValue();
            ed.launch ("Attack and release", [s, self] (Context& ctx, PluginDut& dut) -> std::function<void()>
            {
                auto r = measureBallistics (dut, ctx, s);
                return [self, r] { if (self) { self->ball = r; self->refresh(); } };
            });
        }
    }

    void refresh()
    {
        const int mode = modes.get();
        std::vector<Plot::Series> series;
        std::vector<Plot::Marker> markers;
        if (mode < 2)
        {
            Plot::Series up, down, unity;
            up.colour = colours::accent; up.label = "rising";
            down.colour = colours::orange; down.label = "falling"; down.dashed = true;
            unity.colour = colours::dim; unity.dashed = true; unity.width = 1.0f;
            if (stat.ok)
                for (size_t i = 0; i < stat.inDb.size(); ++i)
                {
                    const double in = stat.inDb[i];
                    up.x.push_back (in); down.x.push_back (in); unity.x.push_back (in);
                    up.y.push_back (mode == 0 ? stat.outUpDb[i] : stat.outUpDb[i] - in);
                    down.y.push_back (std::isfinite (stat.outDownDb[i]) ? (mode == 0 ? stat.outDownDb[i] : stat.outDownDb[i] - in) : kNaN);
                    unity.y.push_back (mode == 0 ? in : 0.0);
                }
            series = { unity, up };
            if (upDown.getToggleState()) series.push_back (down);
            plot.setTitle (mode == 0 ? "Static curve: output level against input level (1 kHz)" : "Gain change against input level");
            if (stat.ok && std::isfinite (stat.thresholdDb)) markers.push_back ({ stat.thresholdDb, "bend", colours::yellow });
            if (mode == 0) plot.setAxes (false, -80, 6, -90, 12, "dBFS in", "dBFS out");
            else
            {
                std::vector<std::vector<double>> ys { series[1].y };
                auto [lo, hi] = fitRange (ys, 12, 3, -150);
                plot.setAxes (false, -80, 6, lo, hi, "dBFS in", "dB");
            }
        }
        else
        {
            Plot::Series g;
            g.colour = colours::green; g.label = "gain";
            if (ball.ok) { g.x = ball.timeMs; g.y = ball.gainDb; }
            series = { g };
            plot.setTitle ("Gain over time: step from " + juce::String (lowLevel.getValue(), 0) + " to " + juce::String (highLevel.getValue(), 0) + " dBFS and back");
            if (ball.ok)
            {
                markers.push_back ({ 0.0, "step up", colours::dim });
                markers.push_back ({ ball.stepDownMs, "step down", colours::dim });
                if (std::isfinite (ball.attack63Ms)) markers.push_back ({ ball.attack63Ms, "63%", colours::accent });
                if (std::isfinite (ball.release63Ms)) markers.push_back ({ ball.stepDownMs + ball.release63Ms, "63%", colours::orange });
                std::vector<std::vector<double>> ys { ball.gainDb };
                auto [lo, hi] = fitRange (ys, 6, 1.5, -120);
                plot.setAxes (false, ball.timeMs.front(), ball.timeMs.back(), lo, hi, "ms", "dB");
            }
            else plot.setAxes (false, -100, 3000, -12, 3, "ms", "dB");
        }
        plot.setNote (mode < 2 ? (stat.ok ? juce::String() : stat.error) : (ball.ok ? juce::String() : ball.error));
        plot.setSeries (std::move (series));
        plot.setMarkers (std::move (markers));

        std::vector<InfoPanel::Row> rows;
        if (mode < 2 && stat.ok)
        {
            rows.push_back ({ num (stat.thresholdDb, 0, " dBFS"), "bend (threshold, approx.)" });
            rows.push_back ({ std::isfinite (stat.ratioAbove) ? (stat.ratioAbove > 50 ? juce::String ("limiting") : num (stat.ratioAbove, 2, " : 1")) : juce::String ("-"), "ratio above the bend" });
            if (std::isfinite (stat.openDb))
                rows.push_back ({ num (stat.openDb, 0, " / ") + num (stat.closeDb, 0, " dBFS"), "opens / closes at (gate)", colours::accent });
            else
                rows.push_back ({ num (stat.slopeBelow, 2), "slope below (1 = linear, >1 = expanding)" });
            rows.push_back ({ dbStr (stat.gainAtMinus20Db, 2), "gain at -20 dBFS" });
            if (upDown.getToggleState())
                rows.push_back ({ dbStr (stat.maxHysteresisDb), std::isfinite (stat.openDb) ? "hysteresis (open vs close level)" : "hysteresis (rising vs falling)", stat.maxHysteresisDb > 1 ? colours::yellow : colours::text });
        }
        else if (mode == 2 && ball.ok)
        {
            rows.push_back ({ num (ball.attack63Ms, 1, " ms"), "attack, 63 %" });
            rows.push_back ({ num (ball.attack90Ms, 1, " ms"), "attack, 90 %" });
            rows.push_back ({ num (ball.release63Ms, 1, " ms"), "release, 63 %" });
            rows.push_back ({ num (ball.release90Ms, 1, " ms"), "release, 90 %" });
            rows.push_back ({ dbStr (ball.gainHighDb - ball.gainLowDb), "gain change on the step" });
            rows.push_back ({ dbStr (ball.overshootDb), "overshoot during attack" });
        }
        info.setRows (rows);
    }

    void fillReport (Report& rep) const override { if (stat.ok) rep.dynamics = stat; if (ball.ok) rep.ballistics = ball; }

    juce::Component controls;
    ModeBar modes { { "Static curve", "Gain change", "Attack & release" }, 103 };
    juce::Slider lowLevel, highLevel;
    juce::ToggleButton upDown { "Rising and falling" };
    Plot plot;
    InfoPanel info;
    StaticResult stat;
    BallisticsResult ball;
};

//------------------------------------------------------------------------------------------------------------------
struct AliasingTab : public Tab
{
    explicit AliasingTab (DeepDiveEditor& e) : Tab (e)
    {
        addAndMakeVisible (controls);
        controls.addAndMakeVisible (modes);
        modes.onChange = [this] (int) { refresh(); };
        addAndMakeVisible (spectro);
        addChildComponent (plot);
        addAndMakeVisible (info);
        info.setHeading ("Aliasing");
        refresh();
    }
    juce::String tabName() const override { return "Aliasing"; }
    bool autoRunnable() const override { return false; }
    void pluginChanged() override { res = {}; spectro.setData ({}, 0, 0, 48000, 4); refresh(); }

    void resized() override
    {
        auto r = getLocalBounds();
        controls.setBounds (r.removeFromTop (30));
        modes.setBounds (controls.getLocalBounds().removeFromLeft (modes.preferredWidth (30)));
        r.removeFromTop (8);
        info.setBounds (r.removeFromRight (230));
        r.removeFromRight (8);
        spectro.setBounds (r);
        plot.setBounds (r);
    }

    void run() override
    {
        AliasSettings s; s.levelDb = ed.levelDb(); s.feed = ed.feed(); s.view = ed.view();
        juce::Component::SafePointer<AliasingTab> self (this);
        ed.launch ("Aliasing", [s, self] (Context& ctx, PluginDut& dut) -> std::function<void()>
        {
            auto r = measureAliasing (dut, ctx, s);
            const double rate = ctx.sampleRate;
            return [self, r, rate] { if (self) { self->res = r; self->fs = rate; self->spectro.setData (r.spectrogramDb, r.frames, r.bins, rate, r.seconds); self->refresh(); } };
        });
    }

    void refresh()
    {
        spectro.setVisible (modes.get() == 0);
        plot.setVisible (modes.get() == 1);
        Plot::Series a, t;
        a.colour = colours::red; a.label = "aliasing"; a.style = Plot::Style::Points;
        t.colour = colours::accent; t.label = "THD"; t.style = Plot::Style::Points;
        for (auto& tn : res.tones) if (tn.ok) { a.x.push_back (tn.freq); a.y.push_back (tn.aliasDbc); t.x.push_back (tn.freq); t.y.push_back (tn.thdDb); }
        plot.setTitle ("Aliased and harmonic energy for loud tones");
        plot.setNote ("Level " + juce::String (ed.levelDb(), 1) + " dBFS. Try 0 dBFS on saturators.");
        plot.setAxes (true, 500, fs / 2, -180, 0, "Hz", "dBc");
        plot.setSeries ({ t, a });

        std::vector<InfoPanel::Row> rows;
        if (res.ok)
        {
            rows.push_back ({ dbStr (res.worstAliasDbc) + "c", "worst aliasing, at " + num (res.worstFreq, 0, " Hz"),
                              res.worstAliasDbc > -60 ? colours::red : (res.worstAliasDbc > -90 ? colours::yellow : colours::green) });
            for (auto& tn : res.tones) if (tn.ok) rows.push_back ({ dbStr (tn.aliasDbc) + "c", "at " + num (tn.freq, 0, " Hz") });
        }
        info.setRows (rows);
    }

    void fillReport (Report& rep) const override { if (res.ok) rep.aliasing = res; }

    juce::Component controls;
    ModeBar modes { { "Spectrogram", "Per tone" }, 104 };
    Spectrogram spectro;
    Plot plot;
    InfoPanel info;
    AliasResult res;
    double fs = 48000;
};

//------------------------------------------------------------------------------------------------------------------
struct PerformanceTab : public Tab
{
    explicit PerformanceTab (DeepDiveEditor& e) : Tab (e)
    {
        addAndMakeVisible (plot);
        addAndMakeVisible (info);
        info.setHeading ("Performance");
        refresh();
    }
    juce::String tabName() const override { return "Performance"; }
    bool autoRunnable() const override { return false; }
    void pluginChanged() override { res = {}; refresh(); }
    void resized() override
    {
        auto r = getLocalBounds();
        info.setBounds (r.removeFromRight (230));
        r.removeFromRight (8);
        plot.setBounds (r);
    }
    void run() override
    {
        juce::Component::SafePointer<PerformanceTab> self (this);
        ed.launch ("Performance", [self] (Context& ctx, PluginDut& dut) -> std::function<void()>
        {
            auto r = measurePerformance (dut, ctx, { 16, 32, 64, 128, 256, 512, 1024, 2048 }, 1.5);
            return [self, r] { if (self) { self->res = r; self->refresh(); } };
        });
    }
    void refresh()
    {
        Plot::Series mean, worst;
        mean.style = worst.style = Plot::Style::Bars;
        mean.colour = colours::accent; mean.label = "average";
        worst.colour = colours::red.withAlpha (0.8f); worst.label = "99th percentile";
        std::vector<std::pair<double, juce::String>> labs;
        double top = 1;
        for (size_t i = 0; i < res.rows.size(); ++i)
        {
            const auto& r = res.rows[i];
            worst.x.push_back ((double) i + 1.15); worst.y.push_back (r.p99Pct);
            mean.x.push_back ((double) i + 0.85); mean.y.push_back (r.meanPct);
            labs.push_back ({ (double) i + 1, juce::String (r.block) });
            top = std::max (top, r.p99Pct);
        }
        plot.setTitle ("CPU per block, % of the real-time budget (one instance, one core)");
        plot.setXLabels (labs);
        plot.setAxes (false, 0.3, (double) juce::jmax<size_t> (1, res.rows.size()) + 0.7, 0, top * 1.25, "block size", "%");
        plot.setSeries ({ worst, mean });

        std::vector<InfoPanel::Row> rows;
        if (res.ok)
        {
            for (auto& r : res.rows)
                if (r.block == 64 || r.block == 128 || r.block == 512)
                    rows.push_back ({ num (r.meanPct, 2, " %"), "at " + juce::String (r.block) + " samples (worst " + num (r.maxPct, 1, " %") + ")" });
            for (auto& r : res.rows)
                if (r.block == 128) rows.push_back ({ juce::String ((int) std::floor (70.0 / juce::jmax (0.001, r.p99Pct))), "instances per core at 128 (70 % load)" });
            rows.push_back ({ num (res.prepareMs, 1, " ms"), "prepareToPlay time" });
            rows.push_back ({ num (res.silenceRatio, 2, " x"), res.silenceRatio > 3 ? "CPU on silence: denormal trouble!" : "CPU on silence after signal",
                              res.silenceRatio > 3 ? colours::red : colours::text });
        }
        info.setRows (rows);
    }
    void fillReport (Report& rep) const override { if (res.ok) rep.performance = res; }

    Plot plot;
    InfoPanel info;
    PerfResult res;
};

//------------------------------------------------------------------------------------------------------------------
struct CheckupTab : public Tab
{
    explicit CheckupTab (DeepDiveEditor& e) : Tab (e)
    {
        addAndMakeVisible (view);
        view.setViewedComponent (&list, false);
        view.setScrollBarsShown (true, false);
    }
    juce::String tabName() const override { return "Checkup"; }
    bool autoRunnable() const override { return false; }
    void pluginChanged() override { has = false; list.clear(); resized(); }
    void resized() override { view.setBounds (getLocalBounds()); list.setSize (view.getWidth() - 12, list.heightFor (view.getWidth())); }
    void run() override
    {
        juce::Component::SafePointer<CheckupTab> self (this);
        ed.launch ("Checkup", [self] (Context& ctx, PluginDut& dut) -> std::function<void()>
        {
            auto r = runCheckup (dut, ctx);
            return [self, r] { if (self) { self->res = r; self->has = true; self->list.setResult (r); self->resized(); } };
        });
    }
    void fillReport (Report& rep) const override { if (has) rep.checkup = res; }

    juce::Viewport view;
    CheckupList list;
    CheckupResult res;
    bool has = false;
};

//------------------------------------------------------------------------------------------------------------------
struct CompareTab : public Tab
{
    explicit CompareTab (DeepDiveEditor& e) : Tab (e)
    {
        addAndMakeVisible (controls);
        controls.addAndMakeVisible (modes);
        modes.onChange = [this] (int) { plot.resetZoom(); refresh(); };
        controls.addAndMakeVisible (snapButton);
        snapButton.setTooltip ("Freeze the plugin's current settings as B. Then change settings (A) and compare.");
        snapButton.onClick = [this]
        {
            if (ed.isBusy()) return;
            ed.proc.syncProbe();
            if (ed.proc.snapshotB()) { bLabel.setText ("B: " + ed.proc.getBName(), juce::dontSendNotification); }
        };
        controls.addAndMakeVisible (loadButton);
        loadButton.onClick = [this]
        {
            if (ed.isBusy()) return;
            chooser = std::make_unique<juce::FileChooser> ("Plugin to compare against", juce::File(), "*.vst3");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                                  [this] (const juce::FileChooser& fc)
                                  {
                                      if (fc.getResult() == juce::File()) return;
                                      juce::String err;
                                      if (ed.proc.loadB (fc.getResult().getFullPathName(), err)) bLabel.setText ("B: " + ed.proc.getBName(), juce::dontSendNotification);
                                      else ed.showMessage ("Couldn't load B", err);
                                  });
        };
        controls.addAndMakeVisible (bLabel);
        bLabel.setText ("B: none yet", juce::dontSendNotification);
        bLabel.setColour (juce::Label::textColourId, colours::dim);
        addAndMakeVisible (plot);
        addAndMakeVisible (info);
        info.setHeading ("A / B");
        refresh();
    }
    juce::String tabName() const override { return "A/B Compare"; }
    bool autoRunnable() const override { return ed.proc.getBDut() != nullptr; }
    void pluginChanged() override { bLabel.setText ("B: none yet", juce::dontSendNotification); res = {}; la = {}; lb = {}; refresh(); }

    void resized() override
    {
        layoutStandard (getLocalBounds(), controls, plot, info);
        auto r = controls.getLocalBounds();
        modes.setBounds (r.removeFromLeft (modes.preferredWidth (30)));
        r.removeFromLeft (12);
        snapButton.setBounds (r.removeFromLeft (190));
        r.removeFromLeft (4);
        loadButton.setBounds (r.removeFromLeft (170));
        r.removeFromLeft (10);
        bLabel.setBounds (r);
    }

    void run() override
    {
        auto* b = ed.proc.getBDut();
        if (b == nullptr) { ed.showMessage ("Nothing to compare", "Set B first: take a snapshot of the current settings, or load another plugin."); return; }
        LinearSettings ls; ls.levelDb = ed.levelDb(); ls.feed = ed.feed(); ls.view = ed.view();
        const auto v = ed.view();
        juce::Component::SafePointer<CompareTab> self (this);
        ed.launch ("A/B compare", [b, ls, v, self] (Context& ctx, PluginDut& a) -> std::function<void()>
        {
            auto n = nullTest (a, *b, ctx, v);
            ctx.report (0.4f);
            auto ra = measureLinear (a, ctx, ls);
            ctx.report (0.7f);
            auto rb = measureLinear (*b, ctx, ls);
            return [self, n, ra, rb] { if (self) { self->res = n; self->la = ra; self->lb = rb; self->refresh(); } };
        });
    }

    void refresh()
    {
        const double fs = ed.sampleRate();
        const int mode = modes.get();
        std::vector<Plot::Series> series;
        if (mode == 0)
        {
            Plot::Series a, b;
            a.colour = colours::accent; a.label = "A (now)";
            b.colour = colours::orange; b.label = "B"; b.dashed = true;
            if (la.ok) { a.x = la.freq; a.y = la.magDb; }
            if (lb.ok) { b.x = lb.freq; b.y = lb.magDb; }
            series = { b, a };
            std::vector<std::vector<double>> ys { a.y, b.y };
            auto [lo, hi] = fitRange (ys, 24, 6, -200);
            plot.setTitle ("Magnitude, A against B");
            plot.setAxes (true, 10, fs / 2, juce::jmax (lo, -150.0), hi, "Hz", "dB");
        }
        else if (mode == 1)
        {
            Plot::Series d;
            d.colour = colours::yellow; d.label = "A - B";
            if (la.ok && lb.ok) { d.x = la.freq; for (size_t i = 0; i < la.magDb.size(); ++i) d.y.push_back (la.magDb[i] - lb.magDb[i]); }
            series = { d };
            std::vector<std::vector<double>> ys { d.y };
            auto [lo, hi] = fitRange (ys, 2, 0.5);
            plot.setTitle ("Magnitude difference");
            plot.setAxes (true, 10, fs / 2, lo, hi, "Hz", "dB");
        }
        else
        {
            Plot::Series r;
            r.colour = colours::yellow; r.label = "residual";
            r.x = res.freq; r.y = res.residualDb;
            series = { r };
            plot.setTitle ("Null test residual, relative to A (pink noise)");
            plot.setAxes (true, 20, fs / 2, -160, 10, "Hz", "dB");
        }
        plot.setNote (res.ok ? juce::String() : res.error);
        plot.setSeries (std::move (series));

        std::vector<InfoPanel::Row> rows;
        if (res.ok)
        {
            rows.push_back ({ dbStr (res.depthDb), "null depth", res.depthDb < -90 ? colours::green : (res.depthDb < -40 ? colours::yellow : colours::red) });
            rows.push_back ({ dbStr (res.matchedDepthDb), "null depth, gain-matched" });
            rows.push_back ({ dbStr (res.matchGainDb, 2), "level difference (B to A)" });
            rows.push_back ({ juce::String (res.offset) + " smp", "B is late by" });
            rows.push_back ({ dbStr (res.peakResidualDb), "residual peak" });
            if (la.ok && lb.ok)
            {
                double mx = 0;
                for (size_t i = 0; i < la.freq.size(); ++i) if (la.freq[i] >= 20 && la.freq[i] <= 20000) mx = std::max (mx, std::abs (la.magDb[i] - lb.magDb[i]));
                rows.push_back ({ num (mx, 2, " dB"), "biggest EQ difference 20 Hz - 20 kHz" });
            }
        }
        info.setRows (rows);
    }
    void fillReport (Report& rep) const override { if (res.ok) rep.null = res; }

    juce::Component controls;
    ModeBar modes { { "Magnitude", "Difference", "Residual" }, 105 };
    juce::TextButton snapButton { "Snapshot settings as B" }, loadButton { "Load plugin as B..." };
    juce::Label bLabel;
    std::unique_ptr<juce::FileChooser> chooser;
    Plot plot;
    InfoPanel info;
    NullResult res;
    LinearResult la, lb;
};

//------------------------------------------------------------------------------------------------------------------
struct LiveTab : public Tab, private juce::Timer
{
    explicit LiveTab (DeepDiveEditor& e) : Tab (e)
    {
        addAndMakeVisible (controls);
        controls.addAndMakeVisible (modes);
        modes.onChange = [this] (int) { plot.resetZoom(); };
        controls.addAndMakeVisible (sourceBox);
        sourceBox.addItemList ({ "Signal: input", "Signal: pink noise", "Signal: sine", "Signal: audio file" }, 1);
        sourceBox.setSelectedId (ed.proc.source.load() + 1, juce::dontSendNotification);
        sourceBox.onChange = [this]
        {
            ed.proc.source = sourceBox.getSelectedId() - 1;
            if (ed.proc.source.load() == (int) DeepDiveProcessor::Source::File && ed.proc.getLoopName().isEmpty()) chooseFile();
            restart();
        };
        controls.addAndMakeVisible (fileButton);
        fileButton.onClick = [this] { chooseFile(); };
        controls.addAndMakeVisible (genLevel);
        genLevel.setSliderStyle (juce::Slider::LinearBar);
        genLevel.setRange (-60.0, 0.0, 0.5);
        genLevel.setValue (ed.proc.generatorDb.load(), juce::dontSendNotification);
        genLevel.setTextValueSuffix (" dB signal");
        genLevel.onValueChange = [this] { ed.proc.generatorDb = (float) genLevel.getValue(); };
        controls.addAndMakeVisible (bypass);
        bypass.onClick = [this] { ed.proc.bypassed = bypass.getToggleState(); restart(); };
        controls.addAndMakeVisible (freeze);
        addAndMakeVisible (plot);
        addAndMakeVisible (info);
        info.setHeading ("Live signal");
        freqs = logFrequencies (20.0, 20000.0, 360);
        restart();
        startTimerHz (25);
    }
    ~LiveTab() override { stopTimer(); }

    juce::String tabName() const override { return "Live"; }
    bool autoRunnable() const override { return false; }
    void run() override { restart(); }

    void chooseFile()
    {
        chooser = std::make_unique<juce::FileChooser> ("Audio file to loop", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            if (fc.getResult() == juce::File()) return;
            juce::String err;
            if (ed.proc.loadLoop (fc.getResult(), err)) { ed.proc.source = (int) DeepDiveProcessor::Source::File; sourceBox.setSelectedId (4, juce::dontSendNotification); restart(); }
            else ed.showMessage ("Couldn't load the file", err);
        });
    }

    void restart()
    {
        rate = ed.proc.getCurrentRate();
        lt.setup (rate, 8192, 0.9);
        std::vector<float> a (8192), b (8192);
        while (ed.proc.readLive (a.data(), b.data(), 8192) > 0) {}
    }

    void resized() override
    {
        layoutStandard (getLocalBounds(), controls, plot, info);
        auto r = controls.getLocalBounds();
        modes.setBounds (r.removeFromLeft (modes.preferredWidth (30)));
        r.removeFromLeft (12);
        sourceBox.setBounds (r.removeFromLeft (170));
        r.removeFromLeft (4);
        fileButton.setBounds (r.removeFromLeft (70));
        r.removeFromLeft (4);
        genLevel.setBounds (r.removeFromLeft (140));
        r.removeFromLeft (8);
        bypass.setBounds (r.removeFromLeft (90));
        freeze.setBounds (r.removeFromLeft (90));
    }

    void timerCallback() override
    {
        if (! isShowing()) { std::vector<float> a (16384), b (16384); while (ed.proc.readLive (a.data(), b.data(), 16384) > 0) {} return; }
        if (std::abs (ed.proc.getCurrentRate() - rate) > 1) restart();
        std::vector<float> a (16384), b (16384);
        int got;
        while ((got = ed.proc.readLive (a.data(), b.data(), 16384)) > 0)
            if (! freeze.getToggleState()) lt.push (a.data(), b.data(), (size_t) got);
        if (freeze.getToggleState()) return;

        std::vector<double> mag, ph, coh, inDb;
        lt.read (freqs, mag, ph, coh, inDb);
        const int mode = modes.get();
        Plot::Series s;
        s.x = freqs;
        s.alpha = coh;
        if (mode == 0) { s.y = mag; s.colour = colours::accent; s.label = "transfer"; plot.setTitle ("Live transfer function (output / input of the audio playing now)"); plot.setAxes (true, 20, 20000, -30, 12, "Hz", "dB"); }
        else if (mode == 1) { s.y = ph; s.colour = colours::orange; s.label = "phase"; plot.setTitle ("Live phase"); plot.setAxes (true, 20, 20000, -180, 180, "Hz", "deg"); }
        else
        {
            s.y = coh; s.alpha.clear(); s.colour = colours::green; s.label = "coherence";
            for (auto& v : s.y) v *= 100.0;
            plot.setTitle ("Coherence: how much of the output is explained by the input (100 % = linear)");
            plot.setAxes (true, 20, 20000, 0, 105, "Hz", "%");
        }
        plot.setNote (lt.framesAnalysed() == 0 ? juce::String ("Waiting for audio... (pick a signal, or play something through)") : juce::String ("Faint where the signal has little energy or the plugin isn't linear"));
        plot.setSeries ({ s });

        // readout
        auto at = [&] (double f) { size_t best = 0; for (size_t i = 0; i < freqs.size(); ++i) if (std::abs (std::log (freqs[i] / f)) < std::abs (std::log (freqs[best] / f))) best = i; return best; };
        std::vector<InfoPanel::Row> rows;
        if (lt.framesAnalysed() > 0)
        {
            rows.push_back ({ dbStr (mag[at (100)]), "gain at 100 Hz" });
            rows.push_back ({ dbStr (mag[at (1000)]), "gain at 1 kHz" });
            rows.push_back ({ dbStr (mag[at (10000)]), "gain at 10 kHz" });
            double c = 0; for (double v : coh) c += v;
            rows.push_back ({ num (100.0 * c / (double) coh.size(), 0, " %"), "average coherence" });
            if (auto* l = ed.proc.getLive()) rows.push_back ({ juce::String (l->getLatencySamples()) + " smp", "latency (compensated)" });
        }
        info.setRows (rows);
    }

    juce::Component controls;
    ModeBar modes { { "Transfer", "Phase", "Coherence" }, 106 };
    juce::ComboBox sourceBox;
    juce::TextButton fileButton { "File..." };
    juce::Slider genLevel;
    juce::ToggleButton bypass { "Bypass" }, freeze { "Freeze" };
    std::unique_ptr<juce::FileChooser> chooser;
    Plot plot;
    InfoPanel info;
    LiveTransfer lt;
    std::vector<double> freqs;
    double rate = 48000;
};

//------------------------------------------------------------------------------------------------------------------
class Worker : public juce::Thread
{
public:
    explicit Worker (std::function<void()> f) : Thread ("DeepDive analysis"), fn (std::move (f)) {}
    void run() override { fn(); }
private:
    std::function<void()> fn;
};

} // namespace dd::ui

//==================================================================================================================
// Editor
//==================================================================================================================
DeepDiveEditor::DeepDiveEditor (DeepDiveProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&look);
    tooltips = std::make_unique<juce::TooltipWindow> (this, 600);

    addAndMakeVisible (loadButton);
    loadButton.onClick = [this] { showLoadMenu(); };
    addChildComponent (nameLabel);      // kept for the text; the name is drawn large in the bar under the toolbar
    nameLabel.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    addAndMakeVisible (windowButton);
    windowButton.onClick = [this] { openPluginWindow(); };

    addAndMakeVisible (rateBox);
    for (auto r : { 44100, 48000, 88200, 96000, 192000 }) rateBox.addItem (juce::String (r / 1000.0, r % 1000 ? 1 : 0) + " kHz", r);
    rateBox.setTooltip ("Sample rate for the measurements");
    addAndMakeVisible (blockBox);
    for (auto b : { 32, 64, 128, 256, 512, 1024, 2048, 4096 }) blockBox.addItem (juce::String (b) + " smp", b);
    blockBox.setTooltip ("Block size for the measurements");
    addAndMakeVisible (feedBox);
    feedBox.addItemList ({ "In: L+R", "In: Left", "In: Right", "In: Side" }, 1);
    feedBox.setTooltip ("Where the test signal goes in");
    addAndMakeVisible (viewBox);
    viewBox.addItemList ({ "Out: Left", "Out: Right", "Out: Mid", "Out: Side" }, 1);
    viewBox.setTooltip ("Which output is measured");
    addAndMakeVisible (level);
    level.setSliderStyle (juce::Slider::LinearBar);
    level.setRange (-60.0, 12.0, 0.5);
    level.setTextValueSuffix (" dBFS");
    level.setTooltip ("Test signal level (peak)");
    addAndMakeVisible (autoButton);
    autoButton.setTooltip ("Measure again whenever a parameter of the plugin changes");
    addAndMakeVisible (runButton);
    runButton.onClick = [this] { if (busy) cancel(); else if (! tabs.empty()) tabs[(size_t) current]->run(); };
    addAndMakeVisible (reportButton);
    reportButton.setTooltip ("Save an HTML report (and JSON) of everything measured so far");
    reportButton.onClick = [this] { exportReport(); };

    tabs.push_back (std::make_unique<LinearTab> (*this));
    tabs.push_back (std::make_unique<HarmonicsTab> (*this));
    tabs.push_back (std::make_unique<DynamicsTab> (*this));
    tabs.push_back (std::make_unique<AliasingTab> (*this));
    tabs.push_back (std::make_unique<CompareTab> (*this));
    tabs.push_back (std::make_unique<LiveTab> (*this));
    tabs.push_back (std::make_unique<PerformanceTab> (*this));
    tabs.push_back (std::make_unique<CheckupTab> (*this));
    for (size_t i = 0; i < tabs.size(); ++i)
    {
        auto* b = tabButtons.add (new juce::TextButton (tabs[i]->tabName()));
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1);
        b->onClick = [this, i] { selectTab ((int) i); };
        addAndMakeVisible (b);
        addChildComponent (*tabs[i]);
    }

    // restore UI
    auto& ui = proc.uiState;
    rateBox.setSelectedId ((int) ui.getProperty ("rate", 48000), juce::dontSendNotification);
    blockBox.setSelectedId ((int) ui.getProperty ("block", 512), juce::dontSendNotification);
    feedBox.setSelectedId ((int) ui.getProperty ("feed", 1), juce::dontSendNotification);
    viewBox.setSelectedId ((int) ui.getProperty ("view", 1), juce::dontSendNotification);
    level.setValue ((double) ui.getProperty ("level", -12.0), juce::dontSendNotification);
    autoButton.setToggleState ((bool) ui.getProperty ("auto", true), juce::dontSendNotification);
    for (auto* c : { &rateBox, &blockBox, &feedBox, &viewBox }) c->onChange = [this] { saveUi(); refreshAll(); };
    level.onValueChange = [this] { saveUi(); };
    level.onDragEnd = [this] { if (autoButton.getToggleState() && tabs[(size_t) current]->autoRunnable() && proc.hasPlugin()) tabs[(size_t) current]->run(); };
    autoButton.onClick = [this] { saveUi(); };

    proc.onPluginChanged = [this] { pluginChanged(); };
    pluginChanged();
    selectTab ((int) ui.getProperty ("tab", 0));

    setResizable (true, true);
    setResizeLimits (1100, 620, 2400, 1600);
    setSize ((int) ui.getProperty ("w", 1200), (int) ui.getProperty ("h", 740));
    startTimerHz (30);
}

DeepDiveEditor::~DeepDiveEditor()
{
    stopTimer();
    cancelFlag = true;
    if (worker) worker->stopThread (30000);
    proc.onPluginChanged = nullptr;
    pluginWindow.reset();
    tabs.clear();
    setLookAndFeel (nullptr);
}

void DeepDiveEditor::saveUi()
{
    auto& ui = proc.uiState;
    ui.setProperty ("rate", rateBox.getSelectedId(), nullptr);
    ui.setProperty ("block", blockBox.getSelectedId(), nullptr);
    ui.setProperty ("feed", feedBox.getSelectedId(), nullptr);
    ui.setProperty ("view", viewBox.getSelectedId(), nullptr);
    ui.setProperty ("level", level.getValue(), nullptr);
    ui.setProperty ("auto", autoButton.getToggleState(), nullptr);
    ui.setProperty ("tab", current, nullptr);
    ui.setProperty ("w", getWidth(), nullptr);
    ui.setProperty ("h", getHeight(), nullptr);
}

dd::Feed DeepDiveEditor::feed() const { return (dd::Feed) juce::jlimit (0, 3, feedBox.getSelectedId() - 1); }
dd::View DeepDiveEditor::view() const { return (dd::View) juce::jlimit (0, 3, viewBox.getSelectedId() - 1); }
double DeepDiveEditor::sampleRate() const { return (double) juce::jmax (8000, rateBox.getSelectedId()); }

dd::Context DeepDiveEditor::makeContext()
{
    dd::Context c;
    c.sampleRate = sampleRate();
    c.blockSize = juce::jmax (16, blockBox.getSelectedId());
    c.channels = 2;
    c.cancel = &cancelFlag;
    c.progress = [this] (float p) { progress = p; };
    return c;
}

void DeepDiveEditor::showMessage (const juce::String& title, const juce::String& text)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::InfoIcon).withTitle (title).withMessage (text).withButton ("OK"), nullptr);
}

bool DeepDiveEditor::launch (const juce::String& what, Work work)
{
    if (busy) return false;
    auto* dut = proc.getProbeDut();
    if (dut == nullptr) { statusText = "Load a plugin first (Load plugin, top left)."; repaint(); return false; }
    proc.syncProbe();
    if (worker) { worker->stopThread (1000); worker.reset(); }
    busy = true;
    busyText = what;
    cancelFlag = false;
    progress = 0.0f;
    runButton.setButtonText ("Stop");
    auto ctx = makeContext();
    juce::Component::SafePointer<DeepDiveEditor> self (this);
    const int serial = pluginSerial, tab = current;
    const Stamp stamp { proc.getDescription().name, {},
                        juce::String (ctx.sampleRate / 1000.0, 1) + " kHz, " + juce::String (ctx.blockSize) + " smp, "
                          + juce::String (levelDb(), 1) + " dBFS" };
    worker = std::make_unique<dd::ui::Worker> ([self, ctx, work, dut, serial, tab, stamp]() mutable
    {
        std::function<void()> done;
        try { done = work (ctx, *dut); }
        catch (...) { done = nullptr; }
        juce::MessageManager::callAsync ([self, done, serial, tab, stamp]
        {
            if (self == nullptr) return;
            if (self->pluginSerial != serial)
            {
                // the plugin was swapped while this ran: these numbers belong to the old one, so they are dropped
                self->jobFinished();
                self->statusText = "Result dropped: the plugin changed during the measurement";
                self->repaint();
                return;
            }
            if (done && ! self->cancelFlag.load())
            {
                done();
                if (tab >= 0 && tab < (int) self->stamps.size())
                {
                    auto st = stamp;
                    st.when = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S");
                    self->stamps[(size_t) tab] = st;
                }
            }
            self->jobFinished();
        });
    });
    worker->startThread();
    repaint();
    return true;
}

void DeepDiveEditor::jobFinished()
{
    busy = false;
    statusText = cancelFlag.load() ? busyText + ": stopped" : busyText + ": done";
    runButton.setButtonText ("Run");
    repaint();
}

void DeepDiveEditor::refreshAll()
{
    if (auto* t = dynamic_cast<LinearTab*> (tabs[0].get())) t->refresh();
}

void DeepDiveEditor::timerCallback()
{
    if (busy) repaint (0, 44, getWidth(), 40);
    if (getWidth() != (int) proc.uiState.getProperty ("w", 0) || getHeight() != (int) proc.uiState.getProperty ("h", 0)) saveUi();

    // Auto: re-measure when the plugin's parameters settle after a change
    const int c = proc.getChangeCount();
    if (c != lastChange) { lastChange = c; lastChangeTime = juce::Time::getMillisecondCounter(); return; }
    if (lastChangeTime != 0 && juce::Time::getMillisecondCounter() - lastChangeTime > 180 && ! busy)
    {
        lastChangeTime = 0;
        if (autoButton.getToggleState() && proc.hasPlugin() && tabs[(size_t) current]->autoRunnable()) tabs[(size_t) current]->run();
    }
}

void DeepDiveEditor::selectTab (int i)
{
    current = juce::jlimit (0, (int) tabs.size() - 1, i);
    for (size_t k = 0; k < tabs.size(); ++k) tabs[k]->setVisible ((int) k == current);
    tabButtons[current]->setToggleState (true, juce::dontSendNotification);
    tabs[(size_t) current]->shown();
    saveUi();
    repaint (0, 48, getWidth(), kIdBarHeight);    // the result stamp belongs to the tab
}

void DeepDiveEditor::pluginChanged()
{
    ++pluginSerial;                                      // anything still running belongs to the old plugin
    if (busy) cancelFlag = true;
    stamps.assign (tabs.size(), {});
    pluginWindow.reset();
    const auto& d = proc.getDescription();
    if (proc.hasPlugin())
        nameLabel.setText (d.name + "   " + d.manufacturerName + (d.version.isNotEmpty() ? "  v" + d.version : juce::String()), juce::dontSendNotification);
    else
        nameLabel.setText ("No plugin loaded", juce::dontSendNotification);
    windowButton.setEnabled (proc.hasPlugin());
    for (auto& t : tabs) t->pluginChanged();
    lastChange = proc.getChangeCount();
    lastChangeTime = proc.hasPlugin() ? juce::Time::getMillisecondCounter() : 0;   // first measurement straight away
    repaint();
}

void DeepDiveEditor::showLoadMenu()
{
    if (busy) return;
    if (! installedScanned) { installed = proc.getLoader().findInstalled(); installedScanned = true; }
    juce::PopupMenu m, rec, inst;
    m.addItem (1, "Browse for a .vst3...");
    const auto recent = proc.getRecent();
    for (int i = 0; i < recent.size(); ++i) rec.addItem (100 + i, recent[i]);
    m.addSubMenu ("Recent", rec, ! recent.isEmpty());
    for (int i = 0; i < installed.size(); ++i) inst.addItem (1000 + i, juce::File (installed[i]).getFileNameWithoutExtension());
    m.addSubMenu ("Installed VST3", inst, ! installed.isEmpty());
    m.addSeparator();
    m.addItem (2, "Unload", proc.hasPlugin());
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (loadButton), [this, recent] (int r)
    {
        if (r == 1)
        {
            chooser = std::make_unique<juce::FileChooser> ("Choose a VST3 plugin",
                                                           juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("Common Files").getChildFile ("VST3"), "*.vst3");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectDirectories,
                                  [this] (const juce::FileChooser& fc) { if (fc.getResult() != juce::File()) loadFrom (fc.getResult().getFullPathName()); });
        }
        else if (r == 2) proc.unloadPlugin();
        else if (r >= 1000) loadFrom (installed[r - 1000]);
        else if (r >= 100) loadFrom (recent[r - 100]);
    });
}

void DeepDiveEditor::loadFrom (const juce::String& path)
{
    juce::String err;
    statusText = "Loading " + juce::File (path).getFileName() + "...";
    repaint();
    if (! proc.loadPlugin (path, err)) { statusText = {}; showMessage ("Couldn't load the plugin", err); }
    else statusText = "Loaded " + proc.getDescription().name;
}

void DeepDiveEditor::openPluginWindow()
{
    auto* live = proc.getLive();
    if (live == nullptr) return;
    if (pluginWindow) { pluginWindow->toFront (true); return; }
    juce::Component::SafePointer<DeepDiveEditor> self (this);
    pluginWindow = std::make_unique<dd::ui::PluginWindow> (*live, [self] { if (self) self->pluginWindow.reset(); });
}

void DeepDiveEditor::exportReport()
{
    dd::Report rep;
    const auto& d = proc.getDescription();
    rep.pluginName = d.name.isNotEmpty() ? d.name.toStdString() : std::string ("(no plugin)");
    rep.pluginVendor = d.manufacturerName.toStdString();
    rep.pluginVersion = d.version.toStdString();
    rep.date = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M").toStdString();
    rep.sampleRate = sampleRate();
    rep.blockSize = blockBox.getSelectedId();
    rep.channels = 2;
    for (auto& t : tabs) t->fillReport (rep);

    const auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Save the DeepDive report", dir.getChildFile ("DeepDive " + d.name + ".html"), "*.html");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this, rep] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();
        if (f == juce::File()) return;
        f = f.withFileExtension ("html");
        const bool ok = f.replaceWithText (dd::toHtml (rep)) && f.withFileExtension ("json").replaceWithText (dd::toJson (rep));
        statusText = ok ? "Report saved: " + f.getFileName() + " (and .json)" : "Couldn't write the report";
        if (ok) f.startAsProcess();
        repaint();
    });
}

void DeepDiveEditor::paint (juce::Graphics& g)
{
    using namespace dd::ui::colours;
    g.fillAll (background);
    g.setColour (panel);
    g.fillRect (0, 0, getWidth(), 48);

    // wordmark
    g.setColour (accent);
    g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    g.drawText ("DeepDive", 14, 0, 110, 48, juce::Justification::centredLeft);

    paintIdentity (g, { 0, 48, getWidth(), kIdBarHeight });

    // progress / status line
    auto line = juce::Rectangle<int> (getWidth() - 360, 48 + kIdBarHeight + 6, 346, 24);
    if (busy)
    {
        g.setColour (raised);
        g.fillRoundedRectangle (line.toFloat(), 4.0f);
        g.setColour (accent.withAlpha (0.7f));
        g.fillRoundedRectangle (line.toFloat().withWidth ((float) line.getWidth() * juce::jlimit (0.03f, 1.0f, progress.load())), 4.0f);
        g.setColour (text);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (busyText + "...", line.reduced (8, 0), juce::Justification::centredLeft);
    }
    else if (statusText.isNotEmpty())
    {
        g.setColour (dim);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (statusText, line, juce::Justification::centredRight);
    }
}

// The bar under the toolbar: the plugin being tested, big enough to read on any screenshot, and on the right
// which plugin, time and setup the result on this tab came from.
void DeepDiveEditor::paintIdentity (juce::Graphics& g, juce::Rectangle<int> r)
{
    using namespace dd::ui::colours;
    g.setColour (raised);
    g.fillRect (r);
    g.setColour (accent.withAlpha (0.6f));
    g.fillRect (r.removeFromBottom (2));
    r = r.reduced (14, 0);

    const auto& d = proc.getDescription();
    const bool has = proc.hasPlugin();
    const juce::String name = has ? d.name : juce::String ("No plugin loaded");

    // right side first: the result stamp for this tab
    juce::String stampText;
    juce::Colour stampColour = dim;
    if (has && current >= 0 && current < (int) stamps.size() && current < (int) tabs.size())
    {
        const auto& st = stamps[(size_t) current];
        const auto tabName = tabs[(size_t) current]->tabName();
        if (st.plugin.isEmpty()) stampText = "No " + tabName + " result yet for " + name;
        else
        {
            stampText = tabName + " result: " + st.plugin + "   " + st.when + "   " + st.setup;
            stampColour = st.plugin == d.name ? text : red;
        }
    }
    g.setFont (juce::FontOptions (13.0f));
    const int stampW = juce::jmin (r.getWidth() / 2, juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), stampText) + 4);
    g.setColour (stampColour);
    g.drawText (stampText, r.removeFromRight (stampW), juce::Justification::centredRight, true);
    r.removeFromRight (16);

    g.setColour (dim);
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText ("TESTING", r.removeFromLeft (62), juce::Justification::centredLeft);
    g.setColour (has ? text : dim);
    g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    const int nameW = juce::jmin (r.getWidth(), juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), name) + 6);
    g.drawText (name, r.removeFromLeft (nameW), juce::Justification::centredLeft, true);
    if (has)
    {
        juce::String extra;
        if (d.manufacturerName.isNotEmpty()) extra << d.manufacturerName;
        if (d.version.isNotEmpty()) extra << (extra.isEmpty() ? "" : "   ") << "v" << d.version;
        const auto file = juce::File (proc.getPluginPath()).getFileName();
        if (file.isNotEmpty()) extra << (extra.isEmpty() ? "" : "   ") << file;
        // the running instance names itself: if that isn't the plugin the file says, a screenshot would mislead
        if (auto* live = proc.getLive())
            if (live->getName().isNotEmpty() && live->getName() != d.name)
            {
                g.setColour (red);
                g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
                g.drawText ("the running plugin calls itself \"" + live->getName() + "\"", r.withTrimmedLeft (12), juce::Justification::centredLeft, true);
                return;
            }
        g.setColour (dim);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (extra, r.withTrimmedLeft (12), juce::Justification::centredLeft, true);
    }
}

void DeepDiveEditor::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (48).reduced (8, 9);
    top.removeFromLeft (112);
    loadButton.setBounds (top.removeFromLeft (100));
    top.removeFromLeft (8);
    reportButton.setBounds (top.removeFromRight (70));
    top.removeFromRight (6);
    runButton.setBounds (top.removeFromRight (70));
    top.removeFromRight (6);
    autoButton.setBounds (top.removeFromRight (60));
    top.removeFromRight (4);
    level.setBounds (top.removeFromRight (120));
    top.removeFromRight (4);
    viewBox.setBounds (top.removeFromRight (100));
    top.removeFromRight (4);
    feedBox.setBounds (top.removeFromRight (90));
    top.removeFromRight (4);
    blockBox.setBounds (top.removeFromRight (82));
    top.removeFromRight (4);
    rateBox.setBounds (top.removeFromRight (82));
    top.removeFromRight (8);
    windowButton.setBounds (top.removeFromRight (106));
    top.removeFromRight (6);
    nameLabel.setBounds (top);

    r.removeFromTop (kIdBarHeight);
    auto tabRow = r.removeFromTop (36).reduced (8, 6);
    for (auto* b : tabButtons)
    {
        b->setBounds (tabRow.removeFromLeft (b->getBestWidthForHeight (tabRow.getHeight()) + 18));
        tabRow.removeFromLeft (4);
    }
    r = r.reduced (8).withTrimmedTop (2);
    for (auto& t : tabs) t->setBounds (r);
}
