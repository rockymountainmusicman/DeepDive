#pragma once

// The Checkup: an automatic health check of a plugin. Plugin Doctor shows you curves; the Checkup also tells you what is
// wrong: NaNs, denormals, a wrong latency report, block-size or reset dependence, a state that doesn't come back,
// a tail the host will cut off, and so on. Every check gives Pass, Warn, Fail or Info with a plain-English reason.

#include "Measure.h"
#include <cstdio>

namespace dd
{
enum class Status { Pass, Warn, Fail, Info };

inline const char* statusName (Status s)
{
    switch (s) { case Status::Pass: return "pass"; case Status::Warn: return "warn"; case Status::Fail: return "fail"; case Status::Info: return "info"; }
    return "";
}

struct CheckItem
{
    std::string id, title;
    Status status = Status::Info;
    std::string value;     // short headline, e.g. "-142 dB"
    std::string detail;    // what it means
};

struct CheckupResult
{
    std::vector<CheckItem> items;
    int count (Status s) const { int n = 0; for (auto& i : items) if (i.status == s) ++n; return n; }
    bool passed() const { return count (Status::Fail) == 0; }
};

inline std::string fmt (const char* f, double v)
{
    char b[96];
    std::snprintf (b, sizeof (b), f, v);
    return b;
}

inline std::string dbText (double db) { return db <= -199.0 ? std::string ("-inf dB") : fmt ("%.1f dB", db); }

namespace detail
{
    inline bool finite (const Buffer& b) { for (auto& c : b) if (! allFinite (c)) return false; return true; }
    inline double peakDb (const Buffer& b) { double p = 0; for (auto& c : b) p = std::max (p, peakAbs (c)); return toDb (p); }
    inline double rmsDb (const Buffer& b) { double a = 0; for (auto& c : b) a = std::max (a, rms (c)); return toDb (a); }
    inline size_t subnormals (const Buffer& b)
    {
        size_t n = 0;
        for (auto& c : b) for (auto v : c) if (std::fpclassify (v) == FP_SUBNORMAL) ++n;
        return n;
    }
    // residual of a against b, relative to a, worst channel
    inline double nullDb (const Buffer& a, const Buffer& b)
    {
        double worst = -300;
        for (size_t c = 0; c < std::min (a.size(), b.size()); ++c)
        {
            double ea = 0, ed = 0;
            for (size_t i = 0; i < std::min (a[c].size(), b[c].size()); ++i)
            {
                ea += (double) a[c][i] * a[c][i];
                const double d = (double) a[c][i] - b[c][i];
                ed += d * d;
            }
            if (ea <= 1e-30) { if (ed > 1e-30) worst = std::max (worst, 0.0); continue; }
            worst = std::max (worst, ed > 0 ? 10.0 * std::log10 (ed / ea) : -300.0);
        }
        return worst;
    }
    inline Buffer stereoNoise (const Context& ctx, double seconds, double rmsDb, unsigned seed = 3)
    {
        Buffer b;
        for (int c = 0; c < ctx.channels; ++c) b.push_back (pinkNoise ((size_t) (ctx.sampleRate * seconds), fromDb (rmsDb), seed + (unsigned) c));
        return b;
    }
}

inline CheckupResult runCheckup (Dut& d, const Context& ctx)
{
    using namespace detail;
    CheckupResult res;
    auto add = [&] (std::string id, std::string title, Status s, std::string value, std::string det)
    { res.items.push_back ({ std::move (id), std::move (title), s, std::move (value), std::move (det) }); };

    const double fs = ctx.sampleRate;
    const int steps = 14;
    int step = 0;
    auto tick = [&] { ctx.report ((float) ++step / (float) steps); return ctx.cancelled(); };

    std::string originalState;
    const bool canSave = d.saveState (originalState);

    // 1. silence in
    {
        auto out = measureRun (d, ctx, makeBuffer (ctx.channels, (size_t) (fs * 2)));
        if (! finite (out)) add ("silence", "Silence in", Status::Fail, "NaN / Inf", "The plugin outputs invalid samples when it is fed silence.");
        else
        {
            const double r = rmsDb (out);
            if (r > -60) add ("silence", "Silence in", Status::Warn, dbText (r) + " RMS",
                              "Audible output with no input. Fine for a generator or a noise-adding emulation; otherwise it is hiss or hum.");
            else add ("silence", "Silence in", Status::Pass, r <= -199 ? "digital silence" : dbText (r) + " RMS", "No output without input.");
        }
    }
    if (tick()) return res;

    // 2. extreme input
    {
        const size_t n = (size_t) (fs * 0.5);
        struct Torture { const char* name; std::vector<float> x; };
        std::vector<Torture> tests;
        tests.push_back ({ "+12 dBFS noise", whiteNoise (n, 4.0) });
        tests.push_back ({ "DC at full scale", std::vector<float> (n, 1.0f) });
        std::vector<float> nyq (n); for (size_t i = 0; i < n; ++i) nyq[i] = (i & 1) ? -1.0f : 1.0f;
        tests.push_back ({ "Nyquist square", nyq });
        std::vector<float> clicks (n, 0.0f); for (size_t i = 0; i < n; i += (size_t) (fs * 0.05)) clicks[i] = 1.0f;
        tests.push_back ({ "Click train", clicks });
        std::string bad; double worst = -200;
        for (auto& t : tests)
        {
            auto out = measureRun (d, ctx, spread (t.x, Feed::Both, ctx.channels));
            if (! finite (out)) bad += (bad.empty() ? "" : ", ") + std::string (t.name);
            else worst = std::max (worst, peakDb (out));
        }
        if (! bad.empty()) add ("extreme", "Extreme input", Status::Fail, "NaN / Inf", "Invalid output for: " + bad + ". A host would pass that on as a full-scale burst or silence the track.");
        else if (worst > 36) add ("extreme", "Extreme input", Status::Warn, dbText (worst) + " peak", "Stays valid but the output gets very loud (feedback or resonance running away).");
        else add ("extreme", "Extreme input", Status::Pass, dbText (worst) + " peak", "Valid output for +12 dBFS noise, DC, a Nyquist square wave and clicks.");
    }
    if (tick()) return res;

    // 3. denormals after a loud signal stops
    {
        d.prepare (fs, ctx.blockSize, ctx.channels);
        d.reset();
        runThrough (d, stereoNoise (ctx, 1.0, -6.0), ctx.blockSize);
        const auto tail = runThrough (d, makeBuffer (ctx.channels, (size_t) (fs * 3)), ctx.blockSize);
        const size_t sub = subnormals (tail);
        if (sub > 0) add ("denormals", "Denormals", Status::Warn, std::to_string (sub) + " subnormal samples",
                          "The output decays into denormal numbers after the signal stops. On many CPUs these are very slow; flush them to zero.");
        else add ("denormals", "Denormals", Status::Pass, "none", "No denormal numbers in the output while it decays.");
    }
    if (tick()) return res;

    // 4. DC. The input is pink noise with its lows (and so its own mean) removed, so a plugin's
    // DC blocker or low cut can't be mistaken for an added offset. Measured after 0.5 s of settling.
    {
        auto in = stereoNoise (ctx, 2.5, -18.0);
        const double a = std::exp (-2.0 * 3.141592653589793 * 30.0 / fs);
        for (auto& ch : in)
            for (int pass = 0; pass < 2; ++pass)
            {
                double x1 = 0, y1 = 0;
                for (auto& v : ch) { const double y = a * (y1 + v - x1); x1 = v; y1 = y; v = (float) y; }
            }
        auto out = measureRun (d, ctx, in);
        double worst = 0;
        for (size_t c = 0; c < out.size(); ++c)
        {
            const size_t lat = (size_t) std::max (0, d.latencySamples());
            const size_t from = lat + (size_t) (fs * 0.5);
            double m = 0, mi = 0; size_t n = 0;
            for (size_t i = from; i < out[c].size(); ++i, ++n) { m += (double) out[c][i]; mi += (double) in[c][i - lat]; }
            if (n > 0) worst = std::max (worst, std::abs ((m - mi) / (double) n));
        }
        const double db = toDb (worst);
        if (db > -50) add ("dc", "DC offset", Status::Warn, dbText (db), "The plugin adds a DC offset. It eats headroom and makes the next plugin's compressor work harder.");
        else add ("dc", "DC offset", Status::Pass, dbText (db), "No meaningful DC added.");
    }
    if (tick()) return res;

    // 5. reset is clean (and: does the plugin repeat itself at all?)
    double repeatDb = -300;
    {
        const auto in = stereoNoise (ctx, 1.5, -18.0, 21);
        auto a = measureRun (d, ctx, in);
        runThrough (d, stereoNoise (ctx, 0.7, -6.0, 99), ctx.blockSize);   // leave state behind
        d.reset();
        auto b = runThrough (d, in, ctx.blockSize);
        repeatDb = nullDb (a, b);
        if (repeatDb <= -100) add ("reset", "Reset", Status::Pass, repeatDb <= -299 ? "bit-identical" : dbText (repeatDb), "After a reset the plugin behaves exactly as it did the first time.");
        else add ("reset", "Reset", Status::Warn, dbText (repeatDb) + " difference",
                  "Output differs after a reset, so offline bounces won't repeat exactly. Usually a random generator (noise, drift) or an LFO "
                  "phase that reset() doesn't put back, or a delay line / envelope that isn't cleared.");
    }
    if (tick()) return res;
    const bool repeatable = repeatDb <= -100;
    // For a plugin that doesn't repeat itself, a difference only counts if it is clearly bigger than run-to-run.
    auto judge = [&] (double nd, double warnAt, double failAt, Status& st)
    {
        if (repeatable) { st = nd <= warnAt ? Status::Pass : (nd <= failAt ? Status::Warn : Status::Fail); return; }
        st = nd > repeatDb + 6.0 ? Status::Warn : Status::Info;
    };
    const std::string notRepeatable = "Can't judge exactly: the plugin doesn't repeat itself between runs (see Reset), and this difference is no bigger than that.";

    // 6. block size independence
    {
        const auto in = stereoNoise (ctx, 2.0, -18.0, 31);
        auto a = measureRun (d, ctx, in, false);
        auto b = measureRun (d, ctx, in, true);
        const double nd = nullDb (a, b);
        Status st;
        judge (nd, -100, -40, st);
        const std::string v = nd <= -299 ? std::string ("bit-identical") : dbText (nd) + " difference";
        if (st == Status::Pass) add ("blocks", "Block size", st, v, "Same output with random block sizes (1.." + std::to_string (ctx.blockSize) + ") as with fixed blocks.");
        else if (st == Status::Info) add ("blocks", "Block size", st, v, notRepeatable);
        else if (st == Status::Warn) add ("blocks", "Block size", st, v,
                                          "Output depends on the host's block size, usually per-block smoothing or modulation. Bounces at different buffer sizes won't null.");
        else add ("blocks", "Block size", st, v,
                  "Output changes a lot with the block size. Expect glitches in hosts that send uneven blocks (most of them, around loops and automation).");
    }
    if (tick()) return res;

    // 7. latency report
    {
        LinearSettings ls; ls.levelDb = -20; ls.sweepSeconds = 0.7; ls.points = 64;
        auto lin = measureLinear (d, ctx, ls);
        if (! lin.ok) add ("latency", "Latency report", Status::Info, "not measurable", lin.error);
        else
        {
            // A filter's response peaks a little after it starts (minimum phase) or in its middle (linear phase).
            // The report is consistent if it lies between the onset and the peak of the impulse response.
            const double rep = lin.reportedLatency, lo = lin.onsetSamples - 1.5, hi = lin.measuredLatency + 1.5;
            const double diff = rep < lo ? rep - lin.onsetSamples : (rep > hi ? rep - lin.measuredLatency : 0.0);
            const std::string v = "reports " + std::to_string (lin.reportedLatency) + ", measured " + fmt ("%.1f", lin.measuredLatency);
            if (std::abs (diff) < 1e-9) add ("latency", "Latency report", Status::Pass, v, "The reported latency matches the real delay, so hosts compensate correctly.");
            else if (std::abs (diff) <= 8) add ("latency", "Latency report", Status::Warn, v,
                                                "Off by about " + fmt ("%.1f", std::abs (diff)) + " samples. Parallel copies (dry/wet in the host, parallel buses) will comb-filter slightly at the top.");
            else add ("latency", "Latency report", Status::Fail, v,
                      "Off by " + fmt ("%.0f", std::abs (diff)) + " samples (" + fmt ("%.2f", std::abs (diff) / fs * 1000.0) + " ms). The host's delay compensation will be wrong and parallel tracks will be out of time.");
        }
    }
    if (tick()) return res;

    // 8. tail
    {
        d.prepare (fs, ctx.blockSize, ctx.channels);
        d.reset();
        const double reported = d.tailSeconds();
        const size_t n = (size_t) (fs * 10.0);
        auto in = makeBuffer (ctx.channels, n);
        for (auto& c : in) c[0] = 1.0f;
        auto out = runThrough (d, in, ctx.blockSize);
        size_t last = 0;
        if (finite (out))
            for (auto& c : out) for (size_t i = 0; i < n; ++i) if (std::abs (c[i]) > 1e-5f) last = std::max (last, i);   // -100 dBFS
        const double tailSec = (double) last / fs - (double) std::max (0, d.latencySamples()) / fs;
        const std::string v = "rings " + fmt ("%.2f s", std::max (0.0, tailSec)) + ", reports " + (reported > 1e6 ? std::string ("infinite") : fmt ("%.2f s", reported));
        if (last >= n - 1) add ("tail", "Tail", Status::Warn, "longer than 10 s", "The plugin rings for more than 10 seconds after a click (self-oscillation?).");
        else if (tailSec > reported + 0.25 && reported < 1e6)
            add ("tail", "Tail", Status::Warn, v, "The plugin rings longer than it tells the host, so offline bounces and transport stops can cut its tail off.");
        else add ("tail", "Tail", Status::Pass, v, "Tail length is within what the plugin reports.");
    }
    if (tick()) return res;

    // 9. state round trip
    if (! canSave) add ("state", "State recall", Status::Info, "no state", "The plugin has no saveable state (or the device can't save it).");
    else
    {
        const auto in = stereoNoise (ctx, 1.0, -18.0, 41);
        auto a = measureRun (d, ctx, in);
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        for (int p = 0; p < d.numParameters(); ++p) d.setParameter (p, u (rng));
        const bool loaded = d.loadState (originalState);
        auto b = measureRun (d, ctx, in);
        const double nd = nullDb (a, b);
        Status st;
        judge (nd, -100, -40, st);
        if (! loaded) add ("state", "State recall", Status::Fail, "load failed", "The plugin refused its own saved state.");
        else if (st == Status::Pass) add ("state", "State recall", st, nd <= -299 ? "bit-identical" : dbText (nd),
                                          "Scrambling every parameter and loading the saved state brings the sound back exactly. Sessions will recall.");
        else if (st == Status::Info) add ("state", "State recall", st, dbText (nd) + " difference", notRepeatable);
        else add ("state", "State recall", st == Status::Warn && repeatable ? Status::Warn : (repeatable ? Status::Fail : Status::Warn), dbText (nd) + " difference",
                  "After scrambling the parameters and loading the saved state, the plugin sounds different: something isn't saved (or isn't restored).");
    }
    if (tick()) return res;

    // 10. sample rates
    {
        const double rates[] = { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 };
        std::string bad, lat;
        for (double sr : rates)
        {
            Context c2 = ctx;
            c2.sampleRate = sr;
            auto out = measureRun (d, c2, detail::stereoNoise (c2, 0.5, -18.0));
            if (! finite (out)) bad += (bad.empty() ? "" : ", ") + fmt ("%.1f k", sr / 1000.0);
            lat += (lat.empty() ? "" : "  ") + fmt ("%.1fk", sr / 1000.0) + ": " + std::to_string (d.latencySamples());
        }
        d.prepare (fs, ctx.blockSize, ctx.channels);
        if (! bad.empty()) add ("rates", "Sample rates", Status::Fail, "NaN / Inf at " + bad, "Invalid output at some sample rates.");
        else add ("rates", "Sample rates", Status::Pass, "44.1k to 192k", "Valid output at every rate. Latency per rate: " + lat);
    }
    if (tick()) return res;

    // 11. automation torture: every parameter jumps every 64 samples. Then 11b: the switches are set at random once and
    // stay put while only the knobs move, the way people really automate. Flipping switches often resets a plugin's state, which can hide a
    // filter that blows up while its knobs move.
    std::vector<int> knobs;
    for (int p = 0; p < d.numParameters(); ++p) if (! d.parameterIsSwitch (p) && ! d.parameterIsBypass (p)) knobs.push_back (p);
    auto automationPass = [&] (const std::vector<int>& moving, const std::vector<int>& setOnce, const std::string& id, const std::string& title, const std::string& what)
    {
        d.prepare (fs, ctx.blockSize, ctx.channels);
        if (canSave) d.loadState (originalState);
        {
            std::mt19937 r1 (77);
            std::uniform_real_distribution<float> u1 (0.0f, 1.0f);
            for (int p : setOnce) d.setParameter (p, u1 (r1));      // e.g. switch bands on, pick modes: then leave them
        }
        d.reset();
        auto in = stereoNoise (ctx, 2.0, -18.0, 51);
        const size_t n = in[0].size();
        std::mt19937 rng (9);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        std::vector<float*> ptrs ((size_t) ctx.channels);
        const int np = d.numParameters();
        std::vector<float> now ((size_t) np);
        for (int p = 0; p < np; ++p) now[(size_t) p] = d.getParameter (p);
        std::vector<std::vector<float>> recent, loudest;      // the settings of the last few blocks, and of the loudest moment
        double loudestBlock = -300;
        for (size_t pos = 0; pos < n; pos += 64)
        {
            for (int p : moving) { now[(size_t) p] = u (rng); d.setParameter (p, now[(size_t) p]); }
            const int len = (int) std::min<size_t> (64, n - pos);
            float pk = 0;
            for (int c = 0; c < ctx.channels; ++c) ptrs[(size_t) c] = in[(size_t) c].data() + pos;
            d.process (ptrs.data(), ctx.channels, len);
            for (int c = 0; c < ctx.channels; ++c) for (int i = 0; i < len; ++i) pk = std::max (pk, std::abs (ptrs[(size_t) c][i]));
            recent.push_back (now);
            if (recent.size() > 4) recent.erase (recent.begin());
            if (std::isfinite (pk) && toDb (pk) > loudestBlock) { loudestBlock = toDb (pk); loudest = recent; }
        }
        const bool ok = finite (in);
        const double worst = ok ? peakDb (in) : 0;

        // Loud, but is it the movement? Hold the settings of the loudest moment still and listen again (and those of
        // the few blocks before it, since a plugin that glides is still on its way from them): if they are just as
        // loud standing still, it is the plugin's gain range, not a runaway.
        double heldDb = -300;
        if (ok && worst > 36)
            for (const auto& set : loudest)
            {
                d.reset();
                for (int p = 0; p < np; ++p) d.setParameter (p, set[(size_t) p]);
                auto held = runThrough (d, stereoNoise (ctx, 1.5, -18.0, 52), ctx.blockSize);
                const size_t settle = (size_t) (fs * 0.5);                 // let parameter smoothing land first
                for (auto& ch : held) ch.erase (ch.begin(), ch.begin() + (std::ptrdiff_t) std::min (settle, ch.size()));
                if (finite (held)) heldDb = std::max (heldDb, peakDb (held));
            }
        if (canSave) d.loadState (originalState);
        const std::string count = moving.size() == 1 ? std::string ("the only ") + what : "all " + std::to_string (moving.size()) + " " + what + "s";
        if (! ok) add (id, title, Status::Fail, "NaN / Inf",
                       "Jumping " + count + " to random values every 64 samples made the plugin output invalid samples.");
        else if (worst > 36 && heldDb >= worst - 6.0)
            add (id, title, Status::Pass, dbText (worst) + " peak",
                 "Stayed valid while " + count + " jumped randomly every 64 samples. The loudest moment (" + dbText (worst) +
                 ") is the plugin's own gain range: holding those settings still is just as loud (" + dbText (heldDb) + "), so nothing runs away.");
        else if (worst > 36) add (id, title, worst - heldDb > 40.0 ? Status::Fail : Status::Warn, dbText (worst) + " peak",
                                  "Jumping " + count + " randomly every 64 samples reached " + dbText (worst) + " peak from -18 dBFS noise, but the same settings held still only reach "
                                  + dbText (heldDb) + ": moving them makes it run away (unsmoothed filter coefficients or feedback, or a gain jump).");
        else add (id, title, Status::Pass, dbText (worst) + " peak", "Stayed valid while " + count + " jumped randomly every 64 samples.");
    };
    if (d.numParameters() == 0) add ("automation", "Automation", Status::Info, "no parameters", "Nothing to automate.");
    else
    {
        std::vector<int> all ((size_t) d.numParameters());
        for (int p = 0; p < d.numParameters(); ++p) all[(size_t) p] = p;
        automationPass (all, {}, "automation", "Automation", "parameter");
    }
    if (tick()) return res;
    if (knobs.empty() || knobs.size() == (size_t) d.numParameters())
        add ("knobs", "Knob sweeps", Status::Info, knobs.empty() ? "no knobs" : "same as Automation",
             knobs.empty() ? "The plugin has only switches." : "The plugin has no switches, so the Automation test already moved only knobs.");
    else
    {
        std::vector<int> switches;
        for (int p = 0; p < d.numParameters(); ++p) if (d.parameterIsSwitch (p) && ! d.parameterIsBypass (p)) switches.push_back (p);   // bypass stays off
        automationPass (knobs, switches, "knobs", "Knob sweeps", "knob");
    }
    if (tick()) return res;

    // 12. CPU
    {
        auto perf = measurePerformance (d, ctx, { ctx.blockSize }, 1.0);
        if (! perf.rows.empty())
        {
            const auto& r = perf.rows[0];
            const std::string v = fmt ("%.2f %% avg", r.meanPct) + fmt (", %.1f %% worst", r.maxPct);
            if (perf.silenceRatio > 3.0)
                add ("cpu", "CPU", Status::Warn, v, fmt ("CPU rises %.1fx when the input goes silent: a sign of denormals in a feedback path.", perf.silenceRatio));
            else if (r.p99Pct > 50.0)
                add ("cpu", "CPU", Status::Warn, v, "Some blocks take more than half the real-time budget at " + std::to_string (r.block) + " samples. Expect dropouts at low latency.");
            else
                add ("cpu", "CPU", Status::Info, v, "One instance at " + std::to_string (r.block) + " samples, " + fmt ("%.0f Hz", fs) + fmt (". Prepare took %.1f ms.", perf.prepareMs));
        }
    }
    if (tick()) return res;

    // 13. loudness and stereo
    {
        auto l = measureLoudness (d, ctx, -20.0, 4.0);
        if (l.ok)
        {
            const bool silent = l.outLufs < -120.0;
            if (silent)
                add ("loudness", "Loudness", Status::Info, "silent", fmt ("Pink noise at %.1f LUFS in, no output with the default settings ", l.inLufs) +
                     "(for example a tuner that mutes, or a plugin that waits for something). The other tests only see silence, so they say little about its sound.");
            else
            {
                std::string det = fmt ("Pink noise at %.1f LUFS in", l.inLufs) + fmt (", %.1f LUFS out", l.outLufs);
                if (ctx.channels >= 2) det += fmt (". Mono in, L/R correlation out %.2f", l.correlation) + (l.correlation < 0.2 ? " (watch mono compatibility)" : "");
                add ("loudness", "Loudness", Status::Info, fmt ("%+.1f dB", l.changeDb), det + ".");
            }
        }
    }
    tick();

    if (canSave) d.loadState (originalState);
    return res;
}

} // namespace dd
