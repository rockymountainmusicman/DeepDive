// DeepDive engine test: runs every measurement against small processors whose answers are known on paper.
// No JUCE needed. Exit code 0 = all good.

#include "../Source/engine/Report.h"
#include <cstdio>
#include <cmath>
#include <map>

using namespace dd;

static int failures = 0;
static void check (bool ok, const char* what, double got = kNaN, double want = kNaN)
{
    std::printf ("%s  %-58s", ok ? "ok  " : "FAIL", what);
    if (std::isfinite (got)) std::printf ("  got %.3f", got);
    if (std::isfinite (want)) std::printf ("  want %.3f", want);
    std::printf ("\n");
    if (! ok) ++failures;
}
static bool near (double a, double b, double tol) { return std::abs (a - b) <= tol; }

//------------------------------------------------------------------------------------------------------------------
// Test devices
struct SampleDut : Dut
{
    double fs = 48000;
    int nch = 2;
    void prepare (double sr, int, int ch) override { fs = sr; nch = ch; onPrepare(); }
    void reset() override {}
    virtual void onPrepare() {}
    virtual float tick (int ch, float x) = 0;
    void process (float* const* c, int numCh, int n) override
    {
        for (int ch = 0; ch < numCh; ++ch) for (int i = 0; i < n; ++i) c[ch][i] = tick (ch, c[ch][i]);
    }
};

struct GainDut : SampleDut { double g; explicit GainDut (double db) : g (fromDb (db)) {} float tick (int, float x) override { return (float) (x * g); } };

struct TanhDut : SampleDut { double drive; explicit TanhDut (double d) : drive (d) {} float tick (int, float x) override { return (float) std::tanh (drive * x) / (float) drive; } };

struct AsymDut : SampleDut { float tick (int, float x) override { return x + 0.1f * x * x; } };   // H2 = 0.05 * A

struct HardClipDut : SampleDut { float tick (int, float x) override { return std::clamp (x * 4.0f, -0.5f, 0.5f); } };

struct LowpassDut : SampleDut
{
    double f0; double b0, b1, b2, a1, a2; double z[2][2] {};
    explicit LowpassDut (double f) : f0 (f) {}
    void onPrepare() override
    {
        const double w = 2 * pi * f0 / fs, al = std::sin (w) / (2 * 0.7071), c = std::cos (w), a0 = 1 + al;
        b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    void reset() override { for (auto& zz : z) zz[0] = zz[1] = 0; }
    float tick (int ch, float x) override
    {
        auto& s = z[ch & 1];
        const double y = b0 * x + s[0];
        s[0] = b1 * x - a1 * y + s[1];
        s[1] = b2 * x - a2 * y;
        return (float) y;
    }
};

struct DelayDut : SampleDut
{
    int delay, reported;
    std::vector<float> line[2]; size_t pos = 0;
    DelayDut (int d, int r) : delay (d), reported (r) {}
    void onPrepare() override { for (auto& l : line) l.assign ((size_t) delay + 1, 0.0f); }
    void reset() override { for (auto& l : line) std::fill (l.begin(), l.end(), 0.0f); pos = 0; }
    int latencySamples() const override { return reported; }
    void process (float* const* c, int numCh, int n) override
    {
        for (int i = 0; i < n; ++i)
        {
            for (int ch = 0; ch < numCh; ++ch)
            {
                auto& l = line[ch & 1];
                l[pos] = c[ch][i];
                c[ch][i] = l[(pos + 1) % l.size()];
            }
            pos = (pos + 1) % line[0].size();
        }
    }
    float tick (int, float x) override { return x; }
};

// Feed-forward compressor: -20 dB threshold, 4:1, hard knee, 10 ms attack / 100 ms release on the dB gain.
struct CompDut : SampleDut
{
    double env = 0, ga = 0, gr = 0, g = 0;
    void onPrepare() override { ga = std::exp (-1.0 / (0.010 * fs)); gr = std::exp (-1.0 / (0.100 * fs)); }
    void reset() override { env = 0; g = 0; }
    float tick (int, float x) override { return x; }
    void process (float* const* c, int numCh, int n) override
    {
        for (int i = 0; i < n; ++i)
        {
            double peak = 0;
            for (int ch = 0; ch < numCh; ++ch) peak = std::max (peak, (double) std::abs (c[ch][i]));
            // peak hold-ish detector: fast rise, 20 ms fall (smooths the sine's ripple)
            env = peak > env ? peak : env * std::exp (-1.0 / (0.02 * fs));
            const double lvl = toDb (env, -150);
            const double target = lvl > -20 ? -(lvl + 20) * (1 - 1.0 / 4) : 0.0;   // dB of reduction (negative)
            const double coef = target < g ? ga : gr;
            g = target + coef * (g - target);
            const double gl = fromDb (g);
            for (int ch = 0; ch < numCh; ++ch) c[ch][i] = (float) (c[ch][i] * gl);
        }
    }
};

// hard gate: opens over -40 dBFS, closes under -46 dBFS
struct GateDut : SampleDut
{
    double env = 0; bool open = false;
    void reset() override { env = 0; open = false; }
    float tick (int, float x) override { return x; }
    void process (float* const* c, int numCh, int n) override
    {
        for (int i = 0; i < n; ++i)
        {
            const double p = std::abs (c[0][i]);
            env = p > env ? p : env * std::exp (-1.0 / (0.02 * fs));
            const double lvl = toDb (env, -200);
            if (! open && lvl > -40) open = true;
            if (open && lvl < -46) open = false;
            for (int ch = 0; ch < numCh; ++ch) if (! open) c[ch][i] = 0.0f;
        }
    }
};

struct NanDut : SampleDut { float tick (int, float x) override { return std::abs (x) > 1.5f ? std::numeric_limits<float>::quiet_NaN() : x; } };

// gain jumps per block: depends on block size
struct BlockyDut : Dut
{
    int counter = 0;
    void prepare (double, int, int) override {}
    void reset() override { counter = 0; }
    void process (float* const* c, int numCh, int n) override
    {
        const float g = (counter++ % 2) ? 0.5f : 1.0f;
        for (int ch = 0; ch < numCh; ++ch) for (int i = 0; i < n; ++i) c[ch][i] *= g;
    }
};

// linear-phase FIR low-pass, 255 taps, reports its 127-sample delay
struct FirDut : SampleDut
{
    std::vector<double> taps; std::vector<float> hist[2]; size_t pos = 0;
    void onPrepare() override
    {
        taps.resize (255);
        for (int i = 0; i < 255; ++i)
        {
            const double n = i - 127.0, fc = 2000.0 / fs;
            const double sinc = n == 0 ? 2 * fc : std::sin (2 * pi * fc * n) / (pi * n);
            taps[(size_t) i] = sinc * (0.42 - 0.5 * std::cos (2 * pi * i / 254.0) + 0.08 * std::cos (4 * pi * i / 254.0));
        }
        for (auto& h : hist) h.assign (255, 0.0f);
    }
    void reset() override { for (auto& h : hist) std::fill (h.begin(), h.end(), 0.0f); pos = 0; }
    int latencySamples() const override { return 127; }
    float tick (int, float x) override { return x; }
    void process (float* const* c, int numCh, int n) override
    {
        for (int i = 0; i < n; ++i)
        {
            for (int ch = 0; ch < numCh; ++ch)
            {
                auto& h = hist[ch & 1];
                h[pos] = c[ch][i];
                double acc = 0;
                for (size_t k = 0; k < 255; ++k) acc += taps[k] * h[(pos + 255 - k) % 255];
                c[ch][i] = (float) acc;
            }
            pos = (pos + 1) % 255;
        }
    }
};

// reset() forgets to clear the echo
struct LeakyEchoDut : DelayDut
{
    LeakyEchoDut() : DelayDut (2400, 0) {}
    void reset() override { pos = 0; }
    void process (float* const* c, int numCh, int n) override
    {
        for (int i = 0; i < n; ++i)
        {
            for (int ch = 0; ch < numCh; ++ch)
            {
                auto& l = line[ch & 1];
                const float wet = l[(pos + 1) % l.size()];
                l[pos] = c[ch][i];
                c[ch][i] += 0.5f * wet;
            }
            pos = (pos + 1) % line[0].size();
        }
    }
};

// two parameters; only the first is saved
struct ForgetfulDut : SampleDut
{
    float p[2] { 0.5f, 0.5f };
    int numParameters() const override { return 2; }
    std::string parameterName (int i) const override { return i == 0 ? "Gain" : "Tone"; }
    float getParameter (int i) const override { return p[i]; }
    void setParameter (int i, float v) override { p[i] = v; }
    bool saveState (std::string& s) override { s = std::to_string (p[0]); return true; }
    bool loadState (const std::string& s) override { p[0] = std::stof (s); return true; }
    float tick (int, float x) override { return x * p[0] * (0.5f + p[1]); }
};

// one-pole resonant decay with no denormal protection
struct DenormDut : SampleDut
{
    float y[2] {};
    void reset() override { y[0] = y[1] = 0; }
    float tick (int ch, float x) override { y[ch & 1] = x + 0.995f * y[ch & 1]; return y[ch & 1] * 0.005f; }
    double tailSeconds() const override { return 100.0; }
};

// adds a fixed offset
struct OffsetDut : SampleDut { float tick (int, float x) override { return x + 0.01f; } };   // -40 dB

// a DC blocker: removes the input's own lows, adds nothing
struct DcBlockDut : SampleDut
{
    double x1[2] {}, y1[2] {};
    void reset() override { x1[0] = x1[1] = y1[0] = y1[1] = 0; }
    float tick (int ch, float x) override { const int c = ch & 1; const double y = x - x1[c] + 0.9995 * y1[c]; x1[c] = x; y1[c] = y; return (float) y; }
};

// one gain knob from 0 to +60 dB: loud at the top, but steady
struct BigGainDut : SampleDut
{
    float v = 0.0f;
    int numParameters() const override { return 1; }
    std::string parameterName (int) const override { return "Gain"; }
    float getParameter (int) const override { return v; }
    void setParameter (int, float x) override { v = x; }
    float tick (int, float x) override { return x * (float) fromDb (60.0 * v); }
};

// harmless when still, but every parameter change kicks a +60 dB burst (a stand-in for an unsmoothed feedback loop)
struct KickDut : SampleDut
{
    float v = 0.5f; int burst = 0;
    int numParameters() const override { return 1; }
    std::string parameterName (int) const override { return "Tone"; }
    float getParameter (int) const override { return v; }
    void setParameter (int, float x) override { if (x != v) burst = 32; v = x; }
    void reset() override { burst = 0; }
    float tick (int ch, float x) override { const float g = burst > 0 ? 1000.0f : 1.0f; if (ch == nch - 1 && burst > 0) --burst; return x * g; }
};

// a knob that blows up while it moves, and a switch whose flips clear the state (hiding it from full random automation)
struct HiddenRunawayDut : SampleDut
{
    float knob = 0.5f, sw = 0.0f; double y[2] {}; bool moved = false;
    int numParameters() const override { return 2; }
    std::string parameterName (int i) const override { return i == 0 ? "Mode" : "Tone"; }
    bool parameterIsSwitch (int i) const override { return i == 0; }
    float getParameter (int i) const override { return i == 0 ? sw : knob; }
    void setParameter (int i, float v) override
    {
        if (i == 0) { const float s2 = v > 0.5f ? 1.0f : 0.0f; if (s2 != sw) y[0] = y[1] = 0; sw = s2; }
        else { if (v != knob) moved = true; knob = v; }
    }
    void reset() override { y[0] = y[1] = 0; moved = false; }
    float tick (int ch, float x) override
    {
        const int c = ch & 1;
        y[c] = x + (moved ? 1.02 : 0.5) * y[c];      // while moving the pole sits outside the unit circle
        if (ch == nch - 1) moved = false;
        return (float) std::clamp (y[c], -1e30, 1e30);
    }
};

//------------------------------------------------------------------------------------------------------------------
int main()
{
    Context ctx;
    ctx.sampleRate = 48000;
    ctx.blockSize = 512;
    ctx.channels = 2;

    std::printf ("-- FFT\n");
    {
        std::vector<cplx> a (1024);
        for (size_t i = 0; i < a.size(); ++i) a[i] = std::sin (2 * pi * 10 * (double) i / 1024.0);
        auto b = a;
        fft (b); fft (b, true);
        double err = 0; for (size_t i = 0; i < a.size(); ++i) err = std::max (err, std::abs (a[i] - b[i]));
        check (err < 1e-10, "forward + inverse round trip", err);
        const auto m = amplitudeSpectrum (sine (snapToBin (1000, 48000, 8192), 48000, 8192, 0.5).data(), 8192);
        check (near (std::sqrt (toneEnergy (m, 1000.0 * 8192 / 48000.0) / kLobe), 0.5, 0.01), "tone energy reads the amplitude",
               std::sqrt (toneEnergy (m, std::round (1000.0 * 8192 / 48000.0)) / kLobe), 0.5);
    }

    std::printf ("-- Linear\n");
    {
        GainDut g (-6.0);
        LinearSettings s;
        auto r = measureLinear (g, ctx, s);
        check (r.ok, "gain: measures");
        check (near (r.gainAt1kDb, -6.0, 0.05), "gain: -6 dB at 1 kHz", r.gainAt1kDb, -6.0);
        double worst = 0;
        for (size_t i = 0; i < r.freq.size(); ++i) if (r.freq[i] > 20 && r.freq[i] < 20000) worst = std::max (worst, std::abs (r.magDb[i] + 6.0));
        check (worst < 0.1, "gain: flat 20 Hz..20 kHz", worst);
        check (near (r.measuredLatency, 0.0, 0.1), "gain: no latency", r.measuredLatency);
        double ph = 0; for (size_t i = 0; i < r.freq.size(); ++i) if (r.freq[i] > 20 && r.freq[i] < 20000) ph = std::max (ph, std::abs (r.phaseDeg[i]));
        check (ph < 1.0, "gain: zero phase", ph);
        double thd = -300; for (double v : r.thdDb) if (std::isfinite (v)) thd = std::max (thd, v);
        check (thd < -80, "gain: sweep distortion floor under -80 dB", thd);
    }
    {
        LowpassDut lp (1000);
        auto r = measureLinear (lp, ctx, {});
        auto at = [&] (double f) { size_t best = 0; for (size_t i = 0; i < r.freq.size(); ++i) if (std::abs (r.freq[i] - f) < std::abs (r.freq[best] - f)) best = i; return best; };
        check (near (r.magDb[at (1000)], -3.0, 0.3), "lowpass: -3 dB at 1 kHz", r.magDb[at (1000)], -3.0);
        check (near (r.magDb[at (100)], 0.0, 0.2), "lowpass: flat at 100 Hz", r.magDb[at (100)], 0.0);
        const double f10 = r.freq[at (10000)];
        const cplx z = std::exp (cplx (0, -2 * pi * f10 / 48000.0));
        const double want = toDb (std::abs ((lp.b0 + lp.b1 * z + lp.b2 * z * z) / (1.0 + lp.a1 * z + lp.a2 * z * z)));
        check (near (r.magDb[at (10000)], want, 0.3), "lowpass: matches the exact response at 10 kHz", r.magDb[at (10000)], want);
        check (near (r.phaseDeg[at (1000)], -90.0, 3.0), "lowpass: -90 deg at cutoff", r.phaseDeg[at (1000)], -90.0);
        const double gd = r.groupDelayMs[at (100)];
        check (near (gd, 0.225, 0.03), "lowpass: group delay at 100 Hz (2nd-order Butterworth)", gd, 0.225);
    }
    {
        DelayDut dl (480, 480);
        auto r = measureLinear (dl, ctx, {});
        check (near (r.measuredLatency, 480.0, 0.2), "delay: measures 480 samples", r.measuredLatency, 480.0);
        double ph = 0; for (size_t i = 0; i < r.freq.size(); ++i) if (r.freq[i] > 20 && r.freq[i] < 15000) ph = std::max (ph, std::abs (r.phaseDeg[i]));
        check (ph < 2.0, "delay: phase flat once latency removed", ph);
        size_t i1k = 0; for (size_t i = 0; i < r.freq.size(); ++i) if (std::abs (r.freq[i] - 1000) < std::abs (r.freq[i1k] - 1000)) i1k = i;
        check (near (r.groupDelayMs[i1k], 10.0, 0.05), "delay: group delay 10 ms", r.groupDelayMs[i1k], 10.0);
    }

    std::printf ("-- Harmonics\n");
    {
        AsymDut a;
        ToneSettings ts; ts.levelDb = -6.0206;   // amplitude 0.5 -> H2 = 0.025 = -32.04 dBc
        auto t = measureTone (a, ctx, ts);
        check (t.ok, "asym: measures");
        check (near (t.harmonicDbc[0], -32.04, 0.2), "asym: H2 from the tone", t.harmonicDbc[0], -32.04);
        check (t.harmonicDbc[1] < -100, "asym: no H3", t.harmonicDbc[1]);
        check (near (t.thdPct, 2.5, 0.05), "asym: THD 2.5 %", t.thdPct, 2.5);

        LinearSettings ls; ls.levelDb = -6.0206;
        auto l = measureLinear (a, ctx, ls);
        size_t i1k = 0; for (size_t i = 0; i < l.freq.size(); ++i) if (std::abs (l.freq[i] - 1000) < std::abs (l.freq[i1k] - 1000)) i1k = i;
        check (near (l.harmonicDb[0][i1k], -32.04, 1.0), "asym: H2 from the sweep matches", l.harmonicDb[0][i1k], -32.04);
    }
    {
        TanhDut th (3.0);
        ToneSettings ts; ts.levelDb = -12;
        auto t = measureTone (th, ctx, ts);
        check (t.harmonicDbc[0] < -100, "tanh: symmetric, no H2", t.harmonicDbc[0]);
        check (t.harmonicDbc[1] > -40 && t.harmonicDbc[1] < -10, "tanh: strong H3", t.harmonicDbc[1]);
        LinearSettings ls; ls.levelDb = -12;
        auto l = measureLinear (th, ctx, ls);
        size_t i = 0; for (size_t k = 0; k < l.freq.size(); ++k) if (std::abs (l.freq[k] - 1000) < std::abs (l.freq[i] - 1000)) i = k;
        check (near (l.harmonicDb[1][i], t.harmonicDbc[1], 1.5), "tanh: sweep H3 agrees with the tone", l.harmonicDb[1][i], t.harmonicDbc[1]);

        GainDut g (0);
        auto tg = measureTone (g, ctx, ts);
        check (tg.thdnDb < -120, "gain: THD+N below -120 dB", tg.thdnDb);
    }
    {
        GainDut g (0); HardClipDut hc;
        auto sm = measureImdSmpte (g, ctx, -6);
        auto sc = measureImdSmpte (hc, ctx, -6);
        check (sm.imdDb < -100, "IMD SMPTE: clean through a gain", sm.imdDb);
        check (sc.imdPct > 1.0, "IMD SMPTE: high through a hard clipper", sc.imdPct);
    }

    std::printf ("-- Aliasing\n");
    {
        GainDut g (0); HardClipDut hc;
        AliasSettings as; as.freqs = { 5000, 10000 }; as.sweepSeconds = 1.0;
        auto ag = measureAliasing (g, ctx, as);
        auto ah = measureAliasing (hc, ctx, as);
        check (ag.worstAliasDbc < -120, "gain: no aliasing", ag.worstAliasDbc);
        check (ah.worstAliasDbc > -40, "hard clip: aliasing found", ah.worstAliasDbc);
        check (ah.frames > 10 && (int) ah.spectrogramDb.size() == ah.frames * ah.bins, "spectrogram has frames", ah.frames);
    }

    std::printf ("-- Dynamics\n");
    {
        CompDut c;
        StaticSettings ss;
        auto r = measureStatic (c, ctx, ss);
        check (r.ok, "comp: static curve");
        auto outAt = [&] (double in) { for (size_t i = 0; i < r.inDb.size(); ++i) if (near (r.inDb[i], in, 0.01)) return r.outUpDb[i]; return kNaN; };
        check (near (outAt (-40), -40, 0.2), "comp: unity below threshold", outAt (-40), -40);
        check (near (outAt (0), -15, 0.5), "comp: 0 dB in -> -15 dB out (4:1 over -20)", outAt (0), -15);
        check (near (r.thresholdDb, -20, 2.5), "comp: finds the threshold", r.thresholdDb, -20);
        check (near (r.ratioAbove, 4.0, 0.4), "comp: finds the ratio", r.ratioAbove, 4.0);
        check (r.maxHysteresisDb < 0.5, "comp: no hysteresis", r.maxHysteresisDb);

        BallisticsSettings bs;
        auto b = measureBallistics (c, ctx, bs);
        check (b.ok, "comp: ballistics");
        check (near (b.gainHighDb, -7.5, 0.6), "comp: -10 dB step gives 7.5 dB reduction", b.gainHighDb, -7.5);
        check (b.attack63Ms > 5 && b.attack63Ms < 20, "comp: attack ~10 ms", b.attack63Ms, 10);
        check (b.release63Ms > 60 && b.release63Ms < 160, "comp: release ~100 ms", b.release63Ms, 100);
    }

    {
        GateDut gate;
        auto r = measureStatic (gate, ctx, {});
        check (near (r.openDb, -40, 2.1), "gate: opens around -40 dBFS", r.openDb, -40);
        check (near (r.closeDb, -46, 2.1), "gate: closes around -46 dBFS", r.closeDb, -46);
        check (near (r.maxHysteresisDb, 6, 2.1), "gate: 6 dB hysteresis", r.maxHysteresisDb, 6);
        check (near (r.thresholdDb, -40, 2.1), "gate: threshold is the open level", r.thresholdDb, -40);
    }

    std::printf ("-- Null, loudness, performance\n");
    {
        GainDut a (0), b (-0.5);
        DelayDut d (100, 100);
        auto n1 = nullTest (a, d, ctx);
        check (n1.offset == 100 && n1.depthDb < -120, "null: a pure delay nulls once aligned", n1.depthDb);
        auto n2 = nullTest (a, b, ctx);
        check (near (n2.depthDb, toDb (1 - fromDb (-0.5)), 0.2), "null: 0.5 dB gain difference", n2.depthDb, toDb (1 - fromDb (-0.5)));
        check (n2.matchedDepthDb < -120, "null: gain-matched nulls", n2.matchedDepthDb);

        GainDut g6 (-6);
        auto l = measureLoudness (g6, ctx, -20, 4);
        check (near (l.changeDb, -6.0, 0.05), "loudness: -6 dB", l.changeDb, -6.0);
        check (near (l.inLufs, -20.0 + 3.0, 2.5), "loudness: input around -17 LUFS (two channels)", l.inLufs);

        auto p = measurePerformance (g6, ctx, { 64, 512 }, 0.2);
        check (p.ok && p.rows.size() == 2, "performance: two rows");
    }

    std::printf ("-- Checkup\n");
    {
        auto statusOf = [] (const CheckupResult& r, const char* id) { for (auto& i : r.items) if (i.id == id) return i.status; return Status::Info; };

        GainDut clean (0);
        auto c = runCheckup (clean, ctx);
        check (c.passed() && c.count (Status::Warn) == 0, "clean gain passes everything");

        DelayDut liar (256, 0);
        check (statusOf (runCheckup (liar, ctx), "latency") == Status::Fail, "wrong latency report fails");
        DelayDut honest (256, 256);
        check (statusOf (runCheckup (honest, ctx), "latency") == Status::Pass, "right latency report passes");

        LowpassDut lp (1000);
        check (statusOf (runCheckup (lp, ctx), "latency") == Status::Pass, "minimum-phase filter: latency 0 passes");
        FirDut fir;
        check (statusOf (runCheckup (fir, ctx), "latency") == Status::Pass, "linear-phase FIR: centre latency passes");

        NanDut nanny;
        check (statusOf (runCheckup (nanny, ctx), "extreme") == Status::Fail, "NaN on loud input fails");

        BlockyDut blocky;
        check (statusOf (runCheckup (blocky, ctx), "blocks") == Status::Fail, "block-size dependence fails");

        LeakyEchoDut leaky;
        check (statusOf (runCheckup (leaky, ctx), "reset") == Status::Warn, "state surviving reset warns");

        ForgetfulDut forget;
        check (statusOf (runCheckup (forget, ctx), "state") != Status::Pass, "unsaved parameter fails state recall");

        DenormDut den;
        check (statusOf (runCheckup (den, ctx), "denormals") == Status::Warn, "denormals found");
        OffsetDut off;
        check (statusOf (runCheckup (off, ctx), "dc") == Status::Warn, "added DC offset warns");
        DcBlockDut blk;
        check (statusOf (runCheckup (blk, ctx), "dc") == Status::Pass, "a DC blocker is not mistaken for added DC");
        BigGainDut big;
        check (statusOf (runCheckup (big, ctx), "automation") == Status::Pass, "automation: a big but steady gain range passes");
        KickDut kick;
        check (statusOf (runCheckup (kick, ctx), "automation") == Status::Fail, "automation: a 60 dB jump that only happens while moving fails");
        HiddenRunawayDut hid;
        const auto hr = runCheckup (hid, ctx);
        check (statusOf (hr, "knobs") != Status::Pass, "knob sweeps: catch a blow-up that switch flips hide");
        check (statusOf (runCheckup (big, ctx), "knobs") == Status::Info, "knob sweeps: Info when there are no switches");

        Report rep;
        rep.pluginName = "Test <gain>";
        rep.checkup = c;
        rep.linear = measureLinear (clean, ctx, {});
        const auto js = toJson (rep), ht = toHtml (rep);
        check (js.find ("\"checkup\"") != std::string::npos && js.find ("Test <gain>") != std::string::npos, "JSON report");
        check (ht.find ("<svg") != std::string::npos && ht.find ("Test &lt;gain&gt;") != std::string::npos, "HTML report escapes and draws");
    }

    std::printf ("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
