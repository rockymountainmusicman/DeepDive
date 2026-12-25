#pragma once

// Exports: a JSON file (for scripts and CI) and a self-contained HTML report with SVG charts (to read, print or send).

#include "Checkup.h"
#include <sstream>
#include <iomanip>
#include <optional>

namespace dd
{
struct Report
{
    std::string pluginName, pluginVersion, pluginVendor, date;
    double sampleRate = 48000;
    int blockSize = 512, channels = 2;
    std::string settingsNote;                 // e.g. the plugin's preset or the swept parameter

    std::optional<LinearResult> linear;
    std::optional<ToneResult> tone;
    std::optional<StaticResult> dynamics;
    std::optional<BallisticsResult> ballistics;
    std::optional<AliasResult> aliasing;
    std::optional<PerfResult> performance;
    std::optional<LoudnessResult> loudness;
    std::optional<ImdResult> imdSmpte, imdCcif;
    std::optional<CheckupResult> checkup;
    std::optional<NullResult> null;
};

namespace json
{
    inline std::string esc (const std::string& s)
    {
        std::string o;
        for (char c : s)
        {
            switch (c)
            {
                case '"': o += "\\\""; break;
                case '\\': o += "\\\\"; break;
                case '\n': o += "\\n"; break;
                case '\r': break;
                case '\t': o += "\\t"; break;
                default:
                    if ((unsigned char) c < 0x20) { char b[8]; std::snprintf (b, sizeof (b), "\\u%04x", c); o += b; }
                    else o += c;
            }
        }
        return o;
    }
    inline std::string num (double v)
    {
        if (! std::isfinite (v)) return "null";
        char b[40];
        std::snprintf (b, sizeof (b), "%.6g", v);
        return b;
    }
    inline std::string arr (const std::vector<double>& v)
    {
        std::string o = "[";
        for (size_t i = 0; i < v.size(); ++i) { if (i) o += ","; o += num (v[i]); }
        return o + "]";
    }
    inline std::string str (const std::string& s) { return "\"" + esc (s) + "\""; }
}

inline std::string toJson (const Report& r)
{
    using namespace json;
    std::ostringstream o;
    o << "{\n  \"tool\": \"DeepDive by Umberfield\",\n";
    o << "  \"plugin\": {\"name\": " << str (r.pluginName) << ", \"vendor\": " << str (r.pluginVendor) << ", \"version\": " << str (r.pluginVersion) << "},\n";
    o << "  \"date\": " << str (r.date) << ", \"sampleRate\": " << num (r.sampleRate) << ", \"blockSize\": " << r.blockSize << ", \"channels\": " << r.channels;
    if (! r.settingsNote.empty()) o << ", \"note\": " << str (r.settingsNote);
    if (r.checkup)
    {
        o << ",\n  \"checkup\": {\"passed\": " << (r.checkup->passed() ? "true" : "false") << ", \"items\": [";
        for (size_t i = 0; i < r.checkup->items.size(); ++i)
        {
            const auto& it = r.checkup->items[i];
            o << (i ? "," : "") << "\n    {\"id\": " << str (it.id) << ", \"title\": " << str (it.title) << ", \"status\": " << str (statusName (it.status))
              << ", \"value\": " << str (it.value) << ", \"detail\": " << str (it.detail) << "}";
        }
        o << "]}";
    }
    if (r.linear && r.linear->ok)
    {
        const auto& l = *r.linear;
        o << ",\n  \"linear\": {\"reportedLatency\": " << l.reportedLatency << ", \"measuredLatency\": " << num (l.measuredLatency)
          << ", \"gainAt1kDb\": " << num (l.gainAt1kDb) << ", \"freq\": " << arr (l.freq) << ", \"magDb\": " << arr (l.magDb)
          << ", \"phaseDeg\": " << arr (l.phaseDeg) << ", \"groupDelayMs\": " << arr (l.groupDelayMs) << ", \"thdDb\": " << arr (l.thdDb) << "}";
    }
    if (r.tone && r.tone->ok)
    {
        const auto& t = *r.tone;
        o << ",\n  \"tone\": {\"freq\": " << num (t.freq) << ", \"levelDb\": " << num (t.levelDb) << ", \"gainDb\": " << num (t.gainDb)
          << ", \"thdPct\": " << num (t.thdPct) << ", \"thdnPct\": " << num (t.thdnPct) << ", \"aliasDbc\": " << num (t.aliasDbc)
          << ", \"noiseDbc\": " << num (t.noiseDbc) << ", \"harmonicsDbc\": " << arr (t.harmonicDbc) << "}";
    }
    if (r.imdSmpte && r.imdSmpte->ok) o << ",\n  \"imdSmptePct\": " << num (r.imdSmpte->imdPct);
    if (r.imdCcif && r.imdCcif->ok) o << ",\n  \"imdCcifPct\": " << num (r.imdCcif->imdPct);
    if (r.dynamics && r.dynamics->ok)
    {
        const auto& d = *r.dynamics;
        o << ",\n  \"static\": {\"inDb\": " << arr (d.inDb) << ", \"outUpDb\": " << arr (d.outUpDb) << ", \"outDownDb\": " << arr (d.outDownDb)
          << ", \"thresholdDb\": " << num (d.thresholdDb) << ", \"ratioAbove\": " << num (d.ratioAbove) << ", \"maxHysteresisDb\": " << num (d.maxHysteresisDb) << "}";
    }
    if (r.ballistics && r.ballistics->ok)
    {
        const auto& b = *r.ballistics;
        o << ",\n  \"ballistics\": {\"attack63Ms\": " << num (b.attack63Ms) << ", \"attack90Ms\": " << num (b.attack90Ms)
          << ", \"release63Ms\": " << num (b.release63Ms) << ", \"release90Ms\": " << num (b.release90Ms) << ", \"overshootDb\": " << num (b.overshootDb) << "}";
    }
    if (r.aliasing && r.aliasing->ok)
    {
        o << ",\n  \"aliasing\": {\"worstDbc\": " << num (r.aliasing->worstAliasDbc) << ", \"worstFreq\": " << num (r.aliasing->worstFreq) << ", \"tones\": [";
        for (size_t i = 0; i < r.aliasing->tones.size(); ++i)
            o << (i ? "," : "") << "{\"freq\": " << num (r.aliasing->tones[i].freq) << ", \"aliasDbc\": " << num (r.aliasing->tones[i].aliasDbc) << "}";
        o << "]}";
    }
    if (r.performance && r.performance->ok)
    {
        o << ",\n  \"performance\": {\"prepareMs\": " << num (r.performance->prepareMs) << ", \"silenceRatio\": " << num (r.performance->silenceRatio) << ", \"rows\": [";
        for (size_t i = 0; i < r.performance->rows.size(); ++i)
        {
            const auto& p = r.performance->rows[i];
            o << (i ? "," : "") << "{\"block\": " << p.block << ", \"meanPct\": " << num (p.meanPct) << ", \"p99Pct\": " << num (p.p99Pct) << ", \"maxPct\": " << num (p.maxPct) << "}";
        }
        o << "]}";
    }
    if (r.loudness && r.loudness->ok)
        o << ",\n  \"loudness\": {\"inLufs\": " << num (r.loudness->inLufs) << ", \"outLufs\": " << num (r.loudness->outLufs)
          << ", \"changeDb\": " << num (r.loudness->changeDb) << ", \"correlation\": " << num (r.loudness->correlation) << "}";
    if (r.null && r.null->ok)
        o << ",\n  \"null\": {\"depthDb\": " << num (r.null->depthDb) << ", \"matchedDepthDb\": " << num (r.null->matchedDepthDb)
          << ", \"offset\": " << r.null->offset << "}";
    o << "\n}\n";
    return o.str();
}

//==================================================================================================================
// HTML
//==================================================================================================================
namespace html
{
    inline std::string esc (const std::string& s)
    {
        std::string o;
        for (char c : s)
        {
            switch (c) { case '<': o += "&lt;"; break; case '>': o += "&gt;"; break; case '&': o += "&amp;"; break;
                         case '"': o += "&quot;"; break; case '\'': o += "&#39;"; break; default: o += c; }
        }
        return o;
    }

    struct Series { std::vector<double> x, y; std::string colour, label; bool dashed = false; };

    // A small SVG line chart. logX for frequency axes.
    inline std::string chart (const std::string& title, const std::vector<Series>& series, double x0, double x1, double y0, double y1,
                              bool logX, const std::string& yUnit, const std::vector<double>& yTicks, const std::vector<double>& xTicks)
    {
        const double W = 720, H = 260, L = 52, R = 12, T = 26, B = 30;
        auto px = [&] (double x)
        {
            const double t = logX ? (std::log (std::max (x, 1e-9)) - std::log (x0)) / (std::log (x1) - std::log (x0)) : (x - x0) / (x1 - x0);
            return L + t * (W - L - R);
        };
        auto py = [&] (double y) { return T + (1.0 - (std::clamp (y, y0, y1) - y0) / (y1 - y0)) * (H - T - B); };
        std::ostringstream o;
        o << std::fixed << std::setprecision (1);
        o << "<svg viewBox='0 0 " << W << " " << H << "' class='chart'><rect x='0' y='0' width='" << W << "' height='" << H << "' fill='#15161b' rx='6'/>";
        o << "<text x='" << L << "' y='17' class='ct'>" << esc (title) << "</text>";
        for (double yt : yTicks)
            o << "<line x1='" << L << "' x2='" << W - R << "' y1='" << py (yt) << "' y2='" << py (yt) << "' class='g'/>"
              << "<text x='" << L - 6 << "' y='" << py (yt) + 4 << "' class='yl'>" << std::setprecision (0) << yt << std::setprecision (1) << "</text>";
        for (double xt : xTicks)
        {
            std::string lab;
            if (logX) lab = xt >= 1000 ? (std::to_string ((int) (xt / 1000)) + "k") : std::to_string ((int) xt);
            else { char b[32]; std::snprintf (b, sizeof (b), "%g", xt); lab = b; }
            o << "<line y1='" << T << "' y2='" << H - B << "' x1='" << px (xt) << "' x2='" << px (xt) << "' class='g'/>"
              << "<text x='" << px (xt) << "' y='" << H - B + 16 << "' class='xl'>" << lab << "</text>";
        }
        o << "<text x='8' y='" << T + 4 << "' class='yl' text-anchor='start'>" << esc (yUnit) << "</text>";
        double lx = W - R - 8;
        for (auto it = series.rbegin(); it != series.rend(); ++it)
        {
            const auto& s = *it;
            std::string d;
            bool pen = false;
            for (size_t i = 0; i < std::min (s.x.size(), s.y.size()); ++i)
            {
                if (! std::isfinite (s.y[i]) || s.x[i] < x0 || s.x[i] > x1) { pen = false; continue; }
                char b[48];
                std::snprintf (b, sizeof (b), "%c%.1f %.1f", pen ? 'L' : 'M', px (s.x[i]), py (s.y[i]));
                d += b;
                pen = true;
            }
            o << "<path d='" << d << "' fill='none' stroke='" << s.colour << "' stroke-width='1.6'" << (s.dashed ? " stroke-dasharray='4 3'" : "") << "/>";
            if (! s.label.empty())
            {
                o << "<text x='" << lx << "' y='17' class='lg' fill='" << s.colour << "'>" << esc (s.label) << "</text>";
                lx -= 10.0 + 7.0 * (double) s.label.size();
            }
        }
        o << "</svg>";
        return o.str();
    }

    inline std::vector<double> freqTicks (double top)
    {
        std::vector<double> t;
        for (double f : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 }) if (f < top) t.push_back (f);
        return t;
    }
    inline std::vector<double> ticks (double a, double b, double step)
    {
        std::vector<double> t;
        for (double v = std::ceil (a / step) * step; v <= b + 1e-9; v += step) t.push_back (v);
        return t;
    }
    inline std::string f1 (double v, const char* unit = "") { if (! std::isfinite (v)) return "–"; char b[48]; std::snprintf (b, sizeof (b), "%.1f%s", v, unit); return b; }
    inline std::string f2 (double v, const char* unit = "") { if (! std::isfinite (v)) return "–"; char b[48]; std::snprintf (b, sizeof (b), "%.3g%s", v, unit); return b; }
}

inline std::string toHtml (const Report& r)
{
    using namespace html;
    std::ostringstream o;
    o << "<!DOCTYPE html><html><head><meta charset='utf-8'><title>DeepDive – " << esc (r.pluginName) << "</title><style>"
         "body{background:#0d0e12;color:#e6e6ea;font:14px/1.45 -apple-system,Segoe UI,Roboto,sans-serif;margin:0;padding:28px;max-width:820px;margin:auto}"
         "h1{font-size:22px;margin:0 0 4px}h2{font-size:16px;margin:28px 0 8px;color:#5fd4ff}.sub{color:#9a9aa6}"
         ".chart{width:100%;margin:6px 0}.ct{fill:#e6e6ea;font-size:12px;font-weight:600}.g{stroke:#2a2b33;stroke-width:1}"
         ".yl{fill:#8b8b96;font-size:10px;text-anchor:end}.xl{fill:#8b8b96;font-size:10px;text-anchor:middle}.lg{font-size:11px;text-anchor:end}"
         "table{border-collapse:collapse;width:100%}td,th{padding:6px 8px;border-bottom:1px solid #23242b;text-align:left;vertical-align:top}"
         "th{color:#9a9aa6;font-weight:500}.pass{color:#5fe08a}.warn{color:#ffc34d}.fail{color:#ff5f6d}.info{color:#5fd4ff}"
         ".pill{display:inline-block;padding:1px 8px;border-radius:9px;font-size:11px;font-weight:700;text-transform:uppercase;background:#1d1e25}"
         ".kv{display:grid;grid-template-columns:repeat(auto-fill,minmax(180px,1fr));gap:8px}.kv div{background:#15161b;border-radius:6px;padding:8px 10px}"
         ".kv b{display:block;font-size:18px}.kv span{color:#9a9aa6;font-size:12px}"
         "@media print{body{background:#fff;color:#000}.chart rect{fill:#fff}.ct{fill:#000}}"
         "</style></head><body>";
    o << "<h1>DeepDive report: " << esc (r.pluginName) << "</h1><div class='sub'>" << esc (r.pluginVendor)
      << (r.pluginVersion.empty() ? "" : " · v" + esc (r.pluginVersion)) << " · " << esc (r.date) << " · " << f1 (r.sampleRate / 1000.0, " kHz")
      << " · " << r.blockSize << " samples · " << r.channels << " ch" << (r.settingsNote.empty() ? "" : " · " + esc (r.settingsNote)) << "</div>";

    if (r.checkup)
    {
        const auto& c = *r.checkup;
        o << "<h2>Checkup: " << (c.passed() ? "<span class='pass'>passed</span>" : "<span class='fail'>problems found</span>") << "</h2>"
          << "<div class='sub'>" << c.count (Status::Pass) << " pass · " << c.count (Status::Warn) << " warn · " << c.count (Status::Fail) << " fail</div><table>";
        for (auto& it : c.items)
            o << "<tr><td><span class='pill " << statusName (it.status) << "'>" << statusName (it.status) << "</span></td><td><b>" << esc (it.title)
              << "</b><br><span class='sub'>" << esc (it.detail) << "</span></td><td>" << esc (it.value) << "</td></tr>";
        o << "</table>";
    }

    if (r.linear && r.linear->ok)
    {
        const auto& l = *r.linear;
        double lo = 1e9, hi = -1e9;
        for (double v : l.magDb) if (std::isfinite (v)) { lo = std::min (lo, v); hi = std::max (hi, v); }
        const double y1 = std::max (6.0, std::ceil ((hi + 3) / 6) * 6), y0 = std::min (-24.0, std::floor ((lo - 3) / 6) * 6);
        const double top = r.sampleRate / 2;
        o << "<h2>Linear response</h2><div class='kv'><div><b>" << f1 (l.gainAt1kDb, " dB") << "</b><span>gain at 1 kHz</span></div>"
          << "<div><b>" << f1 (l.measuredLatency, "") << "</b><span>measured latency (samples)</span></div>"
          << "<div><b>" << l.reportedLatency << "</b><span>reported latency (samples)</span></div></div>";
        o << chart ("Magnitude", { { l.freq, l.magDb, "#5fd4ff", "" } }, 10, top, y0, y1, true, "dB", ticks (y0, y1, (y1 - y0) > 60 ? 12 : 6), freqTicks (top));
        o << chart ("Phase (latency removed)", { { l.freq, l.phaseDeg, "#ffb35f", "" } }, 10, top, -180, 180, true, "deg", { -180, -90, 0, 90, 180 }, freqTicks (top));
        double gmax = 1;
        for (double v : l.groupDelayMs) if (std::isfinite (v)) gmax = std::max (gmax, std::abs (v));
        gmax = std::min (gmax * 1.2, 200.0);
        o << chart ("Group delay", { { l.freq, l.groupDelayMs, "#b48cff", "" } }, 10, top, -gmax * 0.1, gmax, true, "ms", ticks (0, gmax, gmax > 20 ? 10 : (gmax > 4 ? 1 : 0.5)), freqTicks (top));
        bool anyThd = false;
        for (double v : l.thdDb) if (std::isfinite (v) && v > -180) anyThd = true;
        if (anyThd)
            o << chart ("Distortion vs frequency (from the sweep)",
                        { { l.freq, l.thdDb, "#ff5f6d", "THD" }, { l.freq, l.harmonicDb[0], "#5fe08a", "H2", true }, { l.freq, l.harmonicDb[1], "#ffc34d", "H3", true } },
                        10, top, -140, 0, true, "dBc", ticks (-140, 0, 20), freqTicks (top));
    }

    if (r.tone && r.tone->ok)
    {
        const auto& t = *r.tone;
        o << "<h2>Harmonics at " << f1 (t.freq, " Hz") << ", " << f1 (t.levelDb, " dBFS") << "</h2><div class='kv'>"
          << "<div><b>" << f2 (t.thdPct, " %") << "</b><span>THD (" << f1 (t.thdDb, " dB") << ")</span></div>"
          << "<div><b>" << f2 (t.thdnPct, " %") << "</b><span>THD+N (" << f1 (t.thdnDb, " dB") << ")</span></div>"
          << "<div><b>" << f1 (t.aliasDbc, " dBc") << "</b><span>aliasing</span></div>"
          << "<div><b>" << f1 (t.noiseDbc, " dBc") << "</b><span>noise</span></div>"
          << "<div><b>" << f1 (t.evenDbc - t.oddDbc, " dB") << "</b><span>even vs odd</span></div>";
        if (r.imdSmpte && r.imdSmpte->ok) o << "<div><b>" << f2 (r.imdSmpte->imdPct, " %") << "</b><span>IMD SMPTE</span></div>";
        if (r.imdCcif && r.imdCcif->ok) o << "<div><b>" << f2 (r.imdCcif->imdPct, " %") << "</b><span>IMD CCIF</span></div>";
        o << "</div>";
        std::vector<double> fx, fy;
        for (size_t i = 1; i < t.spectrumDb.size(); ++i) { fx.push_back ((double) i * t.binHz); fy.push_back (t.spectrumDb[i]); }
        o << chart ("Output spectrum", { { fx, fy, "#5fd4ff", "" } }, 10, r.sampleRate / 2, -180, 0, true, "dBFS", ticks (-180, 0, 30), freqTicks (r.sampleRate / 2));
    }

    if (r.dynamics && r.dynamics->ok)
    {
        const auto& d = *r.dynamics;
        o << "<h2>Dynamics</h2><div class='kv'><div><b>" << f1 (d.thresholdDb, " dB") << "</b><span>bend (threshold)</span></div>"
          << "<div><b>" << (std::isfinite (d.ratioAbove) ? f1 (d.ratioAbove, ":1") : "–") << "</b><span>ratio above</span></div>"
          << "<div><b>" << f1 (d.maxHysteresisDb, " dB") << "</b><span>hysteresis (up vs down)</span></div></div>";
        const double lo = d.inDb.front(), hi = d.inDb.back();
        o << chart ("Static curve (input vs output, dBFS)",
                    { { d.inDb, d.inDb, "#555", "unity", true }, { d.inDb, d.outUpDb, "#5fd4ff", "rising" }, { d.inDb, d.outDownDb, "#ffb35f", "falling", true } },
                    lo, hi, lo, std::max (hi, 12.0), false, "out", ticks (lo, std::max (hi, 12.0), 12), ticks (lo, hi, 12));
    }
    if (r.ballistics && r.ballistics->ok)
    {
        const auto& b = *r.ballistics;
        o << "<div class='kv' style='margin-top:10px'><div><b>" << f1 (b.attack63Ms, " ms") << "</b><span>attack (63 %)</span></div>"
          << "<div><b>" << f1 (b.attack90Ms, " ms") << "</b><span>attack (90 %)</span></div>"
          << "<div><b>" << f1 (b.release63Ms, " ms") << "</b><span>release (63 %)</span></div>"
          << "<div><b>" << f1 (b.release90Ms, " ms") << "</b><span>release (90 %)</span></div></div>";
        double lo = 0, hi = 0;
        for (double v : b.gainDb) if (std::isfinite (v) && v > -100) { lo = std::min (lo, v); hi = std::max (hi, v); }
        o << chart ("Gain over time (step at 0 ms)", { { b.timeMs, b.gainDb, "#5fe08a", "" } }, b.timeMs.front(), b.timeMs.back(),
                    std::floor (lo - 3), std::ceil (hi + 3), false, "dB", ticks (std::floor (lo - 3), std::ceil (hi + 3), 6), ticks (0, b.timeMs.back(), 500));
    }
    if (r.aliasing && r.aliasing->ok)
    {
        std::vector<double> fx, fy;
        for (auto& t : r.aliasing->tones) if (t.ok) { fx.push_back (t.freq); fy.push_back (t.aliasDbc); }
        o << "<h2>Aliasing</h2><div class='sub'>Worst: " << f1 (r.aliasing->worstAliasDbc, " dBc") << " at " << f1 (r.aliasing->worstFreq, " Hz") << "</div>";
        o << chart ("Aliased energy vs tone frequency", { { fx, fy, "#ff5f6d", "" } }, 500, r.sampleRate / 2, -160, 0, true, "dBc", ticks (-160, 0, 20), freqTicks (r.sampleRate / 2));
    }
    if (r.performance && r.performance->ok)
    {
        o << "<h2>Performance</h2><table><tr><th>Block</th><th>Average</th><th>99th pct</th><th>Worst</th><th>Faster than real time</th></tr>";
        for (auto& p : r.performance->rows)
            o << "<tr><td>" << p.block << "</td><td>" << f2 (p.meanPct, " %") << "</td><td>" << f2 (p.p99Pct, " %") << "</td><td>" << f2 (p.maxPct, " %")
              << "</td><td>" << f1 (p.realtimeX, "x") << "</td></tr>";
        o << "</table><div class='sub'>Prepare: " << f1 (r.performance->prepareMs, " ms") << " · CPU on silence after signal: " << f1 (r.performance->silenceRatio, "x") << "</div>";
    }
    if (r.loudness && r.loudness->ok)
        o << "<h2>Loudness &amp; stereo</h2><div class='kv'><div><b>" << f1 (r.loudness->changeDb, " dB") << "</b><span>loudness change (LUFS)</span></div>"
          << "<div><b>" << f2 (r.loudness->correlation) << "</b><span>L/R correlation out</span></div>"
          << "<div><b>" << f1 (r.loudness->outPeakDb, " dBFS") << "</b><span>output peak</span></div></div>";
    if (r.null && r.null->ok)
    {
        o << "<h2>Null test</h2><div class='kv'><div><b>" << f1 (r.null->depthDb, " dB") << "</b><span>null depth</span></div>"
          << "<div><b>" << f1 (r.null->matchedDepthDb, " dB") << "</b><span>gain-matched</span></div>"
          << "<div><b>" << r.null->offset << "</b><span>offset (samples)</span></div></div>";
        if (! r.null->freq.empty())
            o << chart ("Residual vs frequency", { { r.null->freq, r.null->residualDb, "#ffc34d", "" } }, 20, r.sampleRate / 2, -160, 10, true, "dB", ticks (-160, 0, 20), freqTicks (r.sampleRate / 2));
    }
    o << "<p class='sub' style='margin-top:30px'>Made with DeepDive by Umberfield Audio.</p></body></html>";
    return o.str();
}

} // namespace dd
