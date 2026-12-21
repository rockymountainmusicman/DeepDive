#pragma once

// DeepDive measurements. Each one drives a Dut with a known signal and reads back what it did.
//
//  * measureLinear     : log-sweep transfer function -> magnitude, phase, group delay, impulse and step response,
//                        measured latency, and (from the same sweep) 2nd..5th harmonic distortion versus frequency.
//  * measureTone       : one steady sine -> harmonic spectrum, THD, THD+N, noise, aliasing, DC.
//  * measureImdSmpte / measureImdCcif : intermodulation distortion.
//  * measureStatic     : level staircase up and back down -> input/output curve, threshold, ratio, hysteresis.
//  * measureBallistics : level step -> gain over time, attack and release times.
//  * measureAliasing   : tones near the top + a full-band chirp spectrogram.
//  * measurePerformance: CPU cost per block at many block sizes.
//  * measureLoudness   : BS.1770 loudness change and stereo image on pink noise.
//  * nullCompare       : aligns two outputs and reports how deeply they cancel.

#include "Fft.h"
#include "Dut.h"
#include "Signals.h"
#include <chrono>
#include <limits>
#include <set>
#include <string>
#include <numeric>

namespace dd
{
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kLobe = 2.00434;    // sum of squared BH4 bins around an on-bin sine, relative to its peak bin

inline std::vector<double> logFrequencies (double from, double to, int points)
{
    std::vector<double> f ((size_t) points);
    const double a = std::log (from), b = std::log (to);
    for (int i = 0; i < points; ++i) f[(size_t) i] = std::exp (a + (b - a) * (double) i / (double) std::max (1, points - 1));
    return f;
}

// |H| at frequency f by linear interpolation between FFT bins.
inline double magAt (const std::vector<cplx>& H, double f, double fs)
{
    const double pos = f * (double) H.size() / fs;
    const size_t i = (size_t) std::floor (pos);
    if (i + 1 >= H.size() / 2) return std::abs (H[H.size() / 2]);
    const double t = pos - (double) i;
    return std::abs (H[i]) * (1.0 - t) + std::abs (H[i + 1]) * t;
}

inline cplx valueAt (const std::vector<cplx>& H, double f, double fs)
{
    const double pos = f * (double) H.size() / fs;
    const size_t i = (size_t) std::floor (pos);
    if (i + 1 >= H.size() / 2) return H[H.size() / 2];
    const double t = pos - (double) i;
    return H[i] * (1.0 - t) + H[i + 1] * t;
}

inline bool allFinite (const std::vector<float>& x)
{
    for (auto v : x) if (! std::isfinite (v)) return false;
    return true;
}

//==================================================================================================================
// Linear
//==================================================================================================================
struct LinearSettings
{
    double levelDb = -12.0;          // sweep peak level, dBFS
    Feed feed = Feed::Both;
    View view = View::Left;
    double sweepSeconds = 1.4;       // rounded up to a power-of-two length
    enum class Align { Reported, Peak, None };
    Align align = Align::Reported;   // which delay to take out of the phase: the reported latency (what the host compensates),
                                     // the impulse peak, or none
    int points = 600;
    double fromHz = 10.0;
};

struct LinearResult
{
    bool ok = false;
    std::string error;
    std::vector<double> freq, magDb, phaseDeg, groupDelayMs;
    std::vector<double> harmonicDb[4];   // H2..H5 relative to the fundamental, at each fundamental frequency (NaN if n/a)
    std::vector<double> thdDb;
    std::vector<float> impulse, step;    // impulse[impulseZero] is t = 0
    int impulseZero = 0;
    double measuredLatency = 0.0;        // samples, from the impulse peak
    double onsetSamples = 0.0;           // where the impulse response first reaches 5 % of its peak
    int reportedLatency = 0;
    double gainAt1kDb = 0.0;
    double sampleRate = 48000.0;
};

// 2nd-order Butterworth high-pass at 4 Hz (analog prototype), used as a causal guard band in measureLinear.
inline cplx guardHighpass (double f)
{
    const double w0 = 2.0 * pi * 4.0;
    const cplx sj (0.0, 2.0 * pi * f);
    return (sj * sj) / (sj * sj + std::sqrt (2.0) * w0 * sj + w0 * w0);
}

inline double guardGroupDelaySeconds (double f)
{
    const double df = std::max (0.01, f * 1e-4);
    const double a = std::arg (guardHighpass (f + df)), b = std::arg (guardHighpass (std::max (0.0, f - df)));
    return -std::remainder (a - b, 2.0 * pi) / (2.0 * pi * (f + df - std::max (0.0, f - df)));
}

inline LinearResult measureLinear (Dut& d, const Context& ctx, const LinearSettings& s)
{
    LinearResult r;
    const double fs = ctx.sampleRate;
    r.sampleRate = fs;

    d.prepare (fs, ctx.blockSize, ctx.channels);
    d.reset();
    r.reportedLatency = d.latencySamples();

    const size_t N = nextPow2 ((size_t) (fs * s.sweepSeconds));
    const double f1 = 5.0, f2 = fs * 0.4995, R = std::log (f2 / f1);
    const double tail = std::min (4.0, std::max (0.5, d.tailSeconds()));
    const size_t pad = (size_t) r.reportedLatency + (size_t) (fs * tail);

    auto x = logSweep (f1, f2, N, fs, fromDb (s.levelDb));
    x.resize (N + pad, 0.0f);
    ctx.report (0.1f);
    const auto y = pick (runThrough (d, spread (x, s.feed, ctx.channels), ctx.blockSize), s.view);
    if (ctx.cancelled()) { r.error = "Cancelled"; return r; }
    if (! allFinite (y)) { r.error = "The plugin produced NaN or infinite samples"; return r; }
    ctx.report (0.5f);

    const size_t M = nextPow2 (N + pad) * 2;
    auto X = realFft (x, M), Y = realFft (y, M);
    double maxX2 = 0;
    for (auto& v : X) maxX2 = std::max (maxX2, std::norm (v));

    // Deconvolve. The excitation has nothing below f1, so a hard band edge there would ring for a long time,
    // both ways in time, and leak into the harmonic slots. Instead we apply a known *causal* high-pass (2nd-order
    // Butterworth at 4 Hz) whose ringing only goes forward, and divide it back out when reading the curves.
    std::vector<cplx> H (M);
    for (size_t k = 0; k < M; ++k)
    {
        const size_t kk = k <= M / 2 ? k : M - k;
        const double f = (double) kk * fs / (double) M;
        const bool inBand = f >= f1 && f <= f2;
        const double eps = maxX2 * (inBand ? 1e-14 : 1e-3);
        cplx hp = guardHighpass (f);
        if (k > M / 2) hp = std::conj (hp);
        H[k] = hp * Y[k] * std::conj (X[k]) / (std::norm (X[k]) + eps);
    }
    fft (H, true);
    std::vector<double> h (M);
    for (size_t i = 0; i < M; ++i) h[i] = H[i].real();

    // latency = the impulse peak in the causal half
    size_t peak = 0;
    double peakVal = 0;
    for (size_t i = 0; i < M / 2; ++i)
        if (std::abs (h[i]) > peakVal) { peakVal = std::abs (h[i]); peak = i; }
    if (peakVal < 1e-9) { r.error = "The plugin is silent for this input (no output to measure)"; return r; }
    r.measuredLatency = (double) peak;

    // Sub-sample peak refinement (parabolic), for plugins with fractional delay.
    if (peak > 0 && peak + 1 < M / 2)
    {
        const double a = std::abs (h[peak - 1]), b = std::abs (h[peak]), c = std::abs (h[peak + 1]);
        const double den = a - 2 * b + c;
        if (std::abs (den) > 1e-12) r.measuredLatency += 0.5 * (a - c) / den;
    }

    for (size_t i = 0; i <= peak; ++i)
        if (std::abs (h[i]) >= 0.05 * peakVal) { r.onsetSamples = (double) i; break; }

    auto harmonicOffset = [&] (int k) { return (double) N * std::log ((double) k) / R; };   // samples before t = 0

    // Linear part: a little before 0 up to the end of the response.
    const size_t pre = (size_t) std::min (256.0, harmonicOffset (2) * 0.25);
    const size_t post = std::min (M / 2, peak + (size_t) (fs * std::max (0.25, std::min (tail, 2.0))));
    const size_t L = pre + post;
    std::vector<double> lin (L);
    for (size_t j = 0; j < L; ++j)
    {
        const long n = (long) j - (long) pre;
        lin[j] = h[(size_t) ((n + (long) M) % (long) M)];
    }
    const size_t fade = L / 10;
    for (size_t j = 0; j < fade; ++j) lin[L - 1 - j] *= 0.5 - 0.5 * std::cos (pi * (double) j / (double) fade);
    for (size_t j = 0; j < pre / 2; ++j) lin[j] *= 0.5 - 0.5 * std::cos (pi * (double) j / (double) (pre / 2));

    const size_t F = std::max<size_t> (65536, nextPow2 (L) * 2);
    std::vector<cplx> A (F), B (F);
    for (size_t j = 0; j < L; ++j)
    {
        const long n = (long) j - (long) pre;
        const size_t idx = (size_t) ((n + (long) F) % (long) F);
        A[idx] = lin[j];
        B[idx] = lin[j] * (double) n;
    }
    fft (A);
    fft (B);

    const double topHz = fs * 0.4995;
    r.freq = logFrequencies (s.fromHz, topHz, s.points);
    const size_t P = r.freq.size();
    r.magDb.resize (P); r.phaseDeg.resize (P); r.groupDelayMs.resize (P); r.thdDb.assign (P, kNaN);
    for (auto& hv : r.harmonicDb) hv.assign (P, kNaN);

    std::vector<double> linMag (P);
    for (size_t i = 0; i < P; ++i)
    {
        const double f = r.freq[i];
        const cplx guard = guardHighpass (f);
        const cplx v = valueAt (A, f, fs) / guard;
        linMag[i] = magAt (A, f, fs) / std::abs (guard);
        r.magDb[i] = toDb (linMag[i]);
        double ph = std::arg (v);
        const double alignBy = s.align == LinearSettings::Align::Reported ? (double) r.reportedLatency
                             : s.align == LinearSettings::Align::Peak ? r.measuredLatency : 0.0;
        ph += 2.0 * pi * f * alignBy / fs;
        ph = std::remainder (ph, 2.0 * pi);
        r.phaseDeg[i] = ph * 180.0 / pi;
        const cplx raw = valueAt (A, f, fs), bv = valueAt (B, f, fs);
        const double gd = (std::norm (raw) > 1e-20 ? (bv / raw).real() : 0.0) - guardGroupDelaySeconds (f) * fs;
        r.groupDelayMs[i] = gd / fs * 1000.0;
    }
    r.gainAt1kDb = toDb (magAt (A, 1000.0, fs) / std::abs (guardHighpass (1000.0)));

    // impulse + step for display: up to half a second
    const size_t show = std::min (L, pre + (size_t) std::min ((double) post, fs * 0.5));
    r.impulse.resize (show); r.step.resize (show);
    r.impulseZero = (int) pre;
    double acc = 0;
    for (size_t j = 0; j < show; ++j)
    {
        r.impulse[j] = (float) lin[j];
        acc += lin[j];
        r.step[j] = (float) acc;
    }

    // Harmonics from the same sweep: the k-th harmonic's impulse response sits N*ln(k)/R samples before t = 0.
    ctx.report (0.8f);
    for (int k = 2; k <= 5; ++k)
    {
        const double off = harmonicOffset (k);
        const double left = harmonicOffset (k + 1) - off;
        const double right = off - (k == 2 ? (double) pre : harmonicOffset (k - 1));
        const double centre = (double) peak - off;
        const long start = (long) std::floor (centre - std::min ((double) pre, 0.3 * left));
        const long end   = (long) std::floor (centre + 0.7 * right);
        if (end <= start) continue;

        std::vector<cplx> Hk (F);
        const long len = end - start;
        for (long j = 0; j < len; ++j)
        {
            const long n = start + j;                                     // time index relative to t = 0
            const long edge = std::max<long> (8, std::min<long> (64, len / 10));          // flat-top slot, short fades
            double w = 1.0;
            if (j < edge) w = 0.5 - 0.5 * std::cos (pi * (double) j / (double) edge);
            else if (j >= len - edge) w = 0.5 - 0.5 * std::cos (pi * (double) (len - 1 - j) / (double) edge);
            const double v = h[(size_t) (((n % (long) M) + (long) M) % (long) M)] * w;
            const long rel = n - (long) std::floor (centre);              // keep the harmonic near 0 in its own FFT
            Hk[(size_t) (((rel % (long) F) + (long) F) % (long) F)] = v;
        }
        fft (Hk);
        const double comp = 1.0;

        for (size_t i = 0; i < P; ++i)
        {
            const double f = r.freq[i];
            if (f * k > f2 * 0.95 || f < f1 * 4 || linMag[i] < 1e-6) continue;
            const double hk = magAt (Hk, f * k, fs) * comp / std::abs (guardHighpass (f * k));
            r.harmonicDb[k - 2][i] = toDb (hk / linMag[i]);
        }
    }
    for (size_t i = 0; i < P; ++i)
    {
        double e = 0; bool any = false;
        for (int k = 0; k < 4; ++k)
            if (std::isfinite (r.harmonicDb[k][i])) { e += std::pow (10.0, r.harmonicDb[k][i] / 10.0); any = true; }
        if (any) r.thdDb[i] = 10.0 * std::log10 (std::max (e, 1e-30));
    }

    r.ok = true;
    ctx.report (1.0f);
    return r;
}

//==================================================================================================================
// Steady tones
//==================================================================================================================
struct ToneSettings
{
    double freq = 1000.0;
    double levelDb = -6.0;
    Feed feed = Feed::Both;
    View view = View::Left;
    int harmonics = 10;
    size_t fftSize = 32768;
    double settleSeconds = 0.3;
    int alignSamples = -1;           // -1: use the plugin's reported latency
};

struct ToneResult
{
    bool ok = false;
    std::string error;
    double freq = 0, levelDb = 0;
    double fundamentalDb = -200;          // output level of the fundamental, dBFS peak
    double gainDb = 0;                    // fundamental out vs in
    std::vector<double> harmonicDbc;      // H2, H3, ... relative to the fundamental; NaN above Nyquist
    double thdPct = 0, thdDb = -200, thdnPct = 0, thdnDb = -200;
    double noiseDbc = -200, aliasDbc = -200, dcDb = -200;
    double evenDbc = -200, oddDbc = -200;
    std::vector<double> spectrumDb;       // display spectrum, dBFS
    double binHz = 1.0;
};

// Runs a sum of sines and returns the analysed spectrum of the steady part (peak-calibrated magnitudes).
struct ToneCapture
{
    bool ok = false;
    std::string error;
    std::vector<double> mag;
    std::vector<double> snapped;
    std::vector<float> segment;
    size_t fftSize = 0;
};

inline ToneCapture captureTones (Dut& d, const Context& ctx, const std::vector<double>& freqs, const std::vector<double>& amps,
                                 Feed feed, View view, size_t F, double settleSeconds, int align)
{
    ToneCapture c;
    const double fs = ctx.sampleRate;
    d.prepare (fs, ctx.blockSize, ctx.channels);
    d.reset();
    const int lat = align >= 0 ? align : std::max (0, d.latencySamples());
    const size_t settle = (size_t) (fs * settleSeconds) + (size_t) lat;
    const size_t total = settle + F;

    std::vector<float> x (total, 0.0f);
    for (size_t t = 0; t < freqs.size(); ++t)
    {
        const double f = snapToBin (freqs[t], fs, F);
        c.snapped.push_back (f);
        const double w = 2.0 * pi * f / fs;
        for (size_t i = 0; i < total; ++i) x[i] += (float) (amps[t] * std::sin (w * (double) i));
    }
    fadeInPlace (x, (size_t) (fs * 0.01));

    const auto y = pick (runThrough (d, spread (x, feed, ctx.channels), ctx.blockSize), view);
    if (! allFinite (y)) { c.error = "The plugin produced NaN or infinite samples"; return c; }
    c.segment.assign (y.end() - (long) F, y.end());
    c.mag = amplitudeSpectrum (c.segment.data(), F);
    c.fftSize = F;
    c.ok = true;
    return c;
}

inline ToneResult measureTone (Dut& d, const Context& ctx, const ToneSettings& s)
{
    ToneResult r;
    const double fs = ctx.sampleRate;
    const size_t F = s.fftSize;
    const double amp = fromDb (s.levelDb);
    auto c = captureTones (d, ctx, { s.freq }, { amp }, s.feed, s.view, F, s.settleSeconds, s.alignSamples);
    if (! c.ok) { r.error = c.error; return r; }

    const double f = c.snapped[0];
    const double binHz = fs / (double) F;
    const double fb = f / binHz;
    const auto& mag = c.mag;
    r.freq = f;
    r.levelDb = s.levelDb;

    const double E1 = toneEnergy (mag, fb);
    r.fundamentalDb = 10.0 * std::log10 (std::max (E1 / kLobe, 1e-40));
    r.gainDb = r.fundamentalDb - s.levelDb;
    if (E1 / kLobe < 1e-14) { r.error = "No output at the test frequency"; r.ok = false; }

    const double nyqBin = (double) (F / 2) - 5.0;
    std::vector<double> excluded { 0.0, fb };   // bins already accounted for
    double harmE = 0, evenE = 0, oddE = 0;
    for (int k = 2; k <= s.harmonics + 1; ++k)
    {
        const double hb = fb * k;
        if (hb >= nyqBin) { r.harmonicDbc.push_back (kNaN); continue; }
        const double e = toneEnergy (mag, hb);
        r.harmonicDbc.push_back (10.0 * std::log10 (std::max (e / std::max (E1, 1e-40), 1e-30)));
        harmE += e;
        (k % 2 == 0 ? evenE : oddE) += e;
        excluded.push_back (hb);
    }

    // folded (aliased) harmonics: harmonics above Nyquist that land somewhere they shouldn't
    std::set<long> aliasBins;
    for (int k = 2; k <= 60; ++k)
    {
        if (fb * k < nyqBin) continue;
        const double ab = foldFrequency (f * k, fs) / binHz;
        bool clash = ab < 6.0;
        for (double e : excluded) if (std::abs (e - ab) < 9.0) clash = true;
        if (! clash) aliasBins.insert (std::lround (ab));
    }
    double aliasE = 0;
    std::vector<double> aliasCentres;
    for (long b : aliasBins)
    {
        bool overlap = false;
        for (double prev : aliasCentres) if (std::abs (prev - (double) b) < 9.0) overlap = true;
        if (overlap) continue;
        aliasCentres.push_back ((double) b);
        aliasE += toneEnergy (mag, (double) b);
    }

    // everything except DC and the fundamental, 20 Hz..20 kHz (or Nyquist)
    double totalE = 0;
    const size_t lo = (size_t) std::ceil (20.0 / binHz), hi = std::min ((size_t) (20000.0 / binHz), F / 2 - 1);
    for (size_t i = std::max<size_t> (lo, 5); i <= hi; ++i)
        if (std::abs ((double) i - fb) > 4.0) totalE += mag[i] * mag[i];

    const double ratio = 1.0 / std::max (E1, 1e-40);
    r.thdPct = 100.0 * std::sqrt (harmE * ratio);
    r.thdDb = 10.0 * std::log10 (std::max (harmE * ratio, 1e-30));
    r.thdnPct = 100.0 * std::sqrt (totalE * ratio);
    r.thdnDb = 10.0 * std::log10 (std::max (totalE * ratio, 1e-30));
    r.aliasDbc = 10.0 * std::log10 (std::max (aliasE * ratio, 1e-30));
    r.evenDbc = 10.0 * std::log10 (std::max (evenE * ratio, 1e-30));
    r.oddDbc = 10.0 * std::log10 (std::max (oddE * ratio, 1e-30));
    r.noiseDbc = 10.0 * std::log10 (std::max ((totalE - harmE - aliasE) * ratio, 1e-30));

    double dc = 0;
    for (auto v : c.segment) dc += v;
    r.dcDb = toDb (std::abs (dc / (double) F));

    // display spectrum: max over groups so narrow peaks survive decimation
    const size_t group = std::max<size_t> (1, (F / 2) / 4096);
    r.binHz = binHz * (double) group;
    for (size_t i = 0; i + group <= F / 2; i += group)
    {
        double m = 0;
        for (size_t j = i; j < i + group; ++j) m = std::max (m, mag[j]);
        r.spectrumDb.push_back (toDb (m, -200.0));
    }

    if (r.error.empty()) r.ok = true;
    return r;
}

struct ImdResult { bool ok = false; std::string error; double imdPct = 0, imdDb = -200; std::vector<double> spectrumDb; double binHz = 1; };

inline ImdResult imdFromCapture (const ToneCapture& c, double fs, const std::vector<double>& refs, const std::vector<double>& products)
{
    ImdResult r;
    if (! c.ok) { r.error = c.error; return r; }
    const double binHz = fs / (double) c.fftSize;
    double refE = 0, prodE = 0;
    for (double f : refs) refE += toneEnergy (c.mag, f / binHz);
    for (double f : products) if (f > 10 && f < fs / 2 - 10 * binHz) prodE += toneEnergy (c.mag, f / binHz);
    r.imdPct = 100.0 * std::sqrt (prodE / std::max (refE, 1e-40));
    r.imdDb = 10.0 * std::log10 (std::max (prodE / std::max (refE, 1e-40), 1e-30));
    const size_t group = std::max<size_t> (1, (c.fftSize / 2) / 4096);
    r.binHz = binHz * (double) group;
    for (size_t i = 0; i + group <= c.fftSize / 2; i += group)
    {
        double m = 0;
        for (size_t j = i; j < i + group; ++j) m = std::max (m, c.mag[j]);
        r.spectrumDb.push_back (toDb (m, -200.0));
    }
    r.ok = true;
    return r;
}

// SMPTE: 60 Hz and 7 kHz at 4:1; products are the sidebands 7 kHz +- n*60 Hz.
inline ImdResult measureImdSmpte (Dut& d, const Context& ctx, double levelDb, Feed feed = Feed::Both, View view = View::Left)
{
    const double a = fromDb (levelDb);
    const size_t F = 65536;
    auto c = captureTones (d, ctx, { 60.0, 7000.0 }, { a * 0.8, a * 0.2 }, feed, view, F, 0.3, -1);
    if (! c.ok) return imdFromCapture (c, ctx.sampleRate, {}, {});
    const double lo = c.snapped[0], hi = c.snapped[1];
    std::vector<double> prods;
    for (int n = 1; n <= 4; ++n) { prods.push_back (hi - n * lo); prods.push_back (hi + n * lo); }
    return imdFromCapture (c, ctx.sampleRate, { hi }, prods);
}

// CCIF: 19 kHz + 20 kHz equal; products 1 kHz (2nd order) and 18 / 21 kHz (3rd order). Needs fs > 44.1 kHz for 21 k.
inline ImdResult measureImdCcif (Dut& d, const Context& ctx, double levelDb, Feed feed = Feed::Both, View view = View::Left)
{
    const double a = fromDb (levelDb) * 0.5;
    const size_t F = 65536;
    auto c = captureTones (d, ctx, { 19000.0, 20000.0 }, { a, a }, feed, view, F, 0.3, -1);
    if (! c.ok) return imdFromCapture (c, ctx.sampleRate, {}, {});
    const double f1 = c.snapped[0], f2 = c.snapped[1];
    return imdFromCapture (c, ctx.sampleRate, { f1, f2 }, { f2 - f1, 2 * f1 - f2, 2 * f2 - f1 });
}

//==================================================================================================================
// Dynamics
//==================================================================================================================
struct StaticSettings
{
    double freq = 1000.0;
    double fromDb = -80.0, toDb = 6.0, stepDb = 2.0;
    double holdSeconds = 0.25;
    bool upAndDown = true;
    Feed feed = Feed::Both;
    View view = View::Left;
};

struct StaticResult
{
    bool ok = false;
    std::string error;
    std::vector<double> inDb, outUpDb, outDownDb;     // outDownDb in the same order as inDb (NaN if not measured)
    double thresholdDb = kNaN;                          // where the curve bends most
    double slopeBelow = kNaN, slopeAbove = kNaN;         // dB out per dB in
    double ratioAbove = kNaN;                           // 1 / slopeAbove
    double maxHysteresisDb = 0;
    double gainAtMinus20Db = kNaN;
    double openDb = kNaN, closeDb = kNaN;              // gates: input level where the output switches on (rising) / off (falling)
};

inline StaticResult measureStatic (Dut& d, const Context& ctx, const StaticSettings& s)
{
    StaticResult r;
    const double fs = ctx.sampleRate;
    const size_t W = (size_t) std::lround (fs / 10.0);      // 100 ms measuring window = whole cycles of 1 kHz at any common rate
    const double f = std::round (s.freq * (double) W / fs) * fs / (double) W;
    const size_t hold = std::max ((size_t) (fs * s.holdSeconds), W + W / 2);

    for (double l = s.fromDb; l <= s.toDb + 1e-9; l += s.stepDb) r.inDb.push_back (l);
    const size_t nUp = r.inDb.size();
    std::vector<double> sched = r.inDb;
    if (s.upAndDown) for (size_t i = nUp - 1; i-- > 0;) sched.push_back (r.inDb[i]);

    d.prepare (fs, ctx.blockSize, ctx.channels);
    d.reset();
    const size_t lat = (size_t) std::max (0, d.latencySamples());
    const size_t total = sched.size() * hold + lat;
    std::vector<float> x (total, 0.0f);
    const double w = 2.0 * pi * f / fs;
    for (size_t st = 0; st < sched.size(); ++st)
    {
        const double a = fromDb (sched[st]);
        for (size_t i = st * hold; i < (st + 1) * hold; ++i) x[i] = (float) (a * std::sin (w * (double) i));
    }
    const auto y = pick (runThrough (d, spread (x, s.feed, ctx.channels), ctx.blockSize), s.view);
    if (! allFinite (y)) { r.error = "The plugin produced NaN or infinite samples"; return r; }

    auto ampAt = [&] (size_t stepIndex)
    {
        const size_t end = (stepIndex + 1) * hold + lat;
        const size_t start = end - W;
        cplx acc = 0;
        for (size_t i = start; i < end; ++i)
            acc += (double) y[i] * cplx (std::cos (w * (double) (i - lat)), -std::sin (w * (double) (i - lat)));
        return toDb (2.0 * std::abs (acc) / (double) W);
    };

    r.outUpDb.resize (nUp);
    r.outDownDb.assign (nUp, kNaN);
    for (size_t i = 0; i < nUp; ++i) r.outUpDb[i] = ampAt (i);
    if (s.upAndDown)
        for (size_t j = 0; j + 1 < nUp; ++j)
        {
            const size_t levelIndex = nUp - 2 - j;
            r.outDownDb[levelIndex] = ampAt (nUp + j);
        }
    r.outDownDb[nUp - 1] = r.outUpDb[nUp - 1];

    // A gate shows up as output dropping to (near) nothing below some level.
    constexpr double off = -140.0;
    auto alive = [&] (double v) { return std::isfinite (v) && v > off; };
    size_t firstOn = nUp;
    for (size_t i = 0; i < nUp; ++i) if (alive (r.outUpDb[i])) { firstOn = i; break; }
    if (firstOn > 0 && firstOn < nUp)
    {
        r.openDb = r.inDb[firstOn];
        if (s.upAndDown)
        {
            size_t lowestOn = firstOn;
            for (size_t i = 0; i < nUp; ++i) if (alive (r.outDownDb[i])) { lowestOn = i; break; }
            r.closeDb = r.inDb[lowestOn];
        }
    }
    for (size_t i = 0; i < nUp; ++i)
        if (alive (r.outDownDb[i]) && alive (r.outUpDb[i])) r.maxHysteresisDb = std::max (r.maxHysteresisDb, std::abs (r.outDownDb[i] - r.outUpDb[i]));
    if (std::isfinite (r.openDb) && std::isfinite (r.closeDb)) r.maxHysteresisDb = std::max (r.maxHysteresisDb, r.openDb - r.closeDb);

    // slope and bend; outputs below the floor count as the floor, so a gate's jump is the bend
    std::vector<double> slope (nUp, kNaN);
    for (size_t i = 1; i < nUp; ++i)
        slope[i] = (std::max (off, r.outUpDb[i]) - std::max (off, r.outUpDb[i - 1])) / (r.inDb[i] - r.inDb[i - 1]);
    double best = 0.15; size_t bend = 0;
    for (size_t i = 2; i + 1 < nUp; ++i)
    {
        if (! std::isfinite (slope[i]) || ! std::isfinite (slope[i + 1]) || ! std::isfinite (slope[i - 1])) continue;
        const double change = std::abs ((slope[i + 1] - slope[i - 1]) * 0.5);
        if (change > best) { best = change; bend = i; }
    }
    auto meanSlope = [&] (size_t a, size_t b)
    {
        double acc = 0; int n = 0;
        for (size_t i = a; i < b; ++i) if (std::isfinite (slope[i])) { acc += slope[i]; ++n; }
        return n ? acc / n : kNaN;
    };
    if (std::isfinite (r.openDb)) { r.thresholdDb = r.openDb; r.slopeBelow = 0.0; r.slopeAbove = meanSlope (firstOn + 1, nUp); }
    else if (bend > 0)
    {
        r.thresholdDb = r.inDb[bend];
        r.slopeBelow = meanSlope (1, bend);
        r.slopeAbove = meanSlope (bend + 1, nUp);
    }
    else
        r.slopeBelow = r.slopeAbove = meanSlope (1, nUp);
    if (std::isfinite (r.slopeAbove) && std::abs (r.slopeAbove) > 1e-6) r.ratioAbove = 1.0 / r.slopeAbove;

    for (size_t i = 0; i < nUp; ++i)
        if (std::abs (r.inDb[i] + 20.0) < s.stepDb * 0.5 + 1e-9) r.gainAtMinus20Db = r.outUpDb[i] - r.inDb[i];

    r.ok = true;
    return r;
}

struct BallisticsSettings
{
    double freq = 1000.0;
    double lowDb = -40.0, highDb = -10.0;
    double preSeconds = 1.0, attackSeconds = 1.0, releaseSeconds = 2.0;
    Feed feed = Feed::Both;
    View view = View::Left;
    int alignSamples = -1;
};

struct BallisticsResult
{
    bool ok = false;
    std::string error;
    std::vector<double> timeMs, gainDb, inDb, outDb;   // 0 ms = the step up
    double stepDownMs = 0;
    double gainLowDb = 0, gainHighDb = 0, gainEndDb = 0;
    double attack63Ms = kNaN, attack90Ms = kNaN, release63Ms = kNaN, release90Ms = kNaN;
    double overshootDb = 0;                             // how far the gain went past its settled value during attack
};

inline BallisticsResult measureBallistics (Dut& d, const Context& ctx, const BallisticsSettings& s)
{
    BallisticsResult r;
    const double fs = ctx.sampleRate;
    d.prepare (fs, ctx.blockSize, ctx.channels);
    d.reset();
    const size_t lat = (size_t) (s.alignSamples >= 0 ? s.alignSamples : std::max (0, d.latencySamples()));
    const size_t n0 = (size_t) (fs * s.preSeconds), n1 = n0 + (size_t) (fs * s.attackSeconds), n2 = n1 + (size_t) (fs * s.releaseSeconds);
    const double w = 2.0 * pi * s.freq / fs;
    std::vector<float> x (n2 + lat, 0.0f);
    const double aLo = fromDb (s.lowDb), aHi = fromDb (s.highDb);
    for (size_t i = 0; i < n2; ++i) x[i] = (float) ((i >= n0 && i < n1 ? aHi : aLo) * std::sin (w * (double) i));
    fadeInPlace (x, (size_t) (fs * 0.01));

    const auto y = pick (runThrough (d, spread (x, s.feed, ctx.channels), ctx.blockSize), s.view);
    if (! allFinite (y)) { r.error = "The plugin produced NaN or infinite samples"; return r; }

    // amplitude envelopes by quadrature demodulation, averaged over one period
    const size_t P = std::max<size_t> (2, (size_t) std::lround (fs / s.freq));
    auto envelope = [&] (const std::vector<float>& v, size_t offset)
    {
        std::vector<double> env (n2, 0.0);
        cplx acc = 0;
        std::vector<cplx> ring (P);
        for (size_t i = 0; i < n2; ++i)
        {
            const size_t src = i + offset;
            const cplx p = (src < v.size() ? (double) v[src] : 0.0) * cplx (std::cos (w * (double) i), -std::sin (w * (double) i));
            acc += p - ring[i % P];
            ring[i % P] = p;
            env[i] = 2.0 * std::abs (acc) / (double) P;
        }
        return env;
    };
    const auto ex = envelope (x, 0);
    const auto ey = envelope (y, lat);

    const size_t dec = std::max<size_t> (1, (size_t) (fs * 0.0005));
    for (size_t i = n0 > fs * 0.1 ? n0 - (size_t) (fs * 0.1) : 0; i < n2; i += dec)
    {
        const double t = ((double) i - (double) n0) / fs * 1000.0;
        r.timeMs.push_back (t);
        r.inDb.push_back (toDb (ex[i]));
        r.outDb.push_back (toDb (ey[i]));
        r.gainDb.push_back (toDb (ey[i]) - toDb (ex[i]));
    }
    r.stepDownMs = (double) (n1 - n0) / fs * 1000.0;

    auto meanGain = [&] (size_t a, size_t b)
    {
        double acc = 0; size_t n = 0;
        for (size_t i = a; i < b; ++i) { acc += toDb (ey[i]) - toDb (ex[i]); ++n; }
        return n ? acc / (double) n : 0.0;
    };
    const size_t tail = (size_t) (fs * 0.1);
    r.gainLowDb = meanGain (n0 - tail, n0);
    r.gainHighDb = meanGain (n1 - tail, n1);
    r.gainEndDb = meanGain (n2 - tail, n2);

    auto crossTime = [&] (size_t from, size_t to, double g0, double g1, double frac)
    {
        if (std::abs (g1 - g0) < 0.5) return kNaN;
        for (size_t i = from + P; i < to; ++i)
        {
            const double g = toDb (ey[i]) - toDb (ex[i]);
            if ((g - g0) / (g1 - g0) >= frac) return (double) (i - from) / fs * 1000.0;
        }
        return kNaN;
    };
    r.attack63Ms = crossTime (n0, n1, r.gainLowDb, r.gainHighDb, 0.632);
    r.attack90Ms = crossTime (n0, n1, r.gainLowDb, r.gainHighDb, 0.9);
    r.release63Ms = crossTime (n1, n2, r.gainHighDb, r.gainEndDb, 0.632);
    r.release90Ms = crossTime (n1, n2, r.gainHighDb, r.gainEndDb, 0.9);

    double extreme = 0;
    for (size_t i = n0 + P; i < n1; ++i)
    {
        const double g = toDb (ey[i]) - toDb (ex[i]);
        const double past = (r.gainHighDb < r.gainLowDb) ? r.gainHighDb - g : g - r.gainHighDb;
        extreme = std::max (extreme, past);
    }
    r.overshootDb = extreme;
    r.ok = true;
    return r;
}

//==================================================================================================================
// Aliasing
//==================================================================================================================
struct AliasSettings
{
    double levelDb = -1.0;
    Feed feed = Feed::Both;
    View view = View::Left;
    std::vector<double> freqs { 1000, 2500, 5000, 7500, 10000, 12500, 15000, 17500 };
    double sweepSeconds = 4.0;
    size_t fftSize = 2048;
    int maxFrames = 400;
};

struct AliasResult
{
    bool ok = false;
    std::string error;
    std::vector<ToneResult> tones;
    double worstAliasDbc = -200, worstFreq = 0;
    int frames = 0, bins = 0;
    std::vector<float> spectrogramDb;   // [frame * bins + bin]
    double sweepFrom = 20, sweepTo = 20000, seconds = 4;
};

inline AliasResult measureAliasing (Dut& d, const Context& ctx, const AliasSettings& s)
{
    AliasResult r;
    const double fs = ctx.sampleRate;
    for (size_t i = 0; i < s.freqs.size(); ++i)
    {
        if (ctx.cancelled()) { r.error = "Cancelled"; return r; }
        if (s.freqs[i] >= fs * 0.45) continue;
        ToneSettings ts;
        ts.freq = s.freqs[i]; ts.levelDb = s.levelDb; ts.feed = s.feed; ts.view = s.view; ts.harmonics = 9; ts.fftSize = 32768;
        auto t = measureTone (d, ctx, ts);
        if (t.ok && t.aliasDbc > r.worstAliasDbc) { r.worstAliasDbc = t.aliasDbc; r.worstFreq = t.freq; }
        r.tones.push_back (t);
        ctx.report (0.5f * (float) (i + 1) / (float) s.freqs.size());
    }

    // linear chirp across the band: in the spectrogram, harmonics rise with it and aliases fold back down
    const size_t total = (size_t) (fs * s.sweepSeconds);
    r.sweepFrom = 20.0; r.sweepTo = fs * 0.49; r.seconds = s.sweepSeconds;
    std::vector<float> x (total);
    const double a = fromDb (s.levelDb), k = (r.sweepTo - r.sweepFrom) / s.sweepSeconds;
    for (size_t i = 0; i < total; ++i)
    {
        const double t = (double) i / fs;
        x[i] = (float) (a * std::sin (2.0 * pi * (r.sweepFrom * t + 0.5 * k * t * t)));
    }
    fadeInPlace (x, (size_t) (fs * 0.005));
    d.prepare (fs, ctx.blockSize, ctx.channels);
    d.reset();
    const size_t lat = (size_t) std::max (0, d.latencySamples());
    x.resize (total + lat, 0.0f);
    const auto y = pick (runThrough (d, spread (x, s.feed, ctx.channels), ctx.blockSize), s.view);
    if (! allFinite (y)) { r.error = "The plugin produced NaN or infinite samples"; return r; }

    const size_t F = s.fftSize;
    const size_t hop = std::max<size_t> (F / 4, total / (size_t) s.maxFrames);
    r.bins = (int) (F / 2);
    for (size_t pos = lat; pos + F <= total + lat; pos += hop)
    {
        const auto m = amplitudeSpectrum (y.data() + pos, F);
        for (int b = 0; b < r.bins; ++b) r.spectrogramDb.push_back ((float) toDb (m[(size_t) b], -160.0));
        ++r.frames;
    }
    r.ok = true;
    ctx.report (1.0f);
    return r;
}

//==================================================================================================================
// Performance
//==================================================================================================================
struct PerfRow { int block = 0; double meanPct = 0, p99Pct = 0, maxPct = 0, realtimeX = 0; };
struct PerfResult
{
    bool ok = false;
    std::vector<PerfRow> rows;
    double prepareMs = 0;
    double silenceRatio = 1.0;   // CPU on silence after a loud signal / CPU on the signal (denormal trouble shows as >> 1)
};

inline PerfResult measurePerformance (Dut& d, const Context& ctx, std::vector<int> blockSizes = { 32, 64, 128, 256, 512, 1024, 2048 },
                                      double secondsPerSize = 1.0)
{
    using clock = std::chrono::steady_clock;
    PerfResult r;
    const double fs = ctx.sampleRate;
    const int maxBlock = *std::max_element (blockSizes.begin(), blockSizes.end());

    auto t0 = clock::now();
    d.prepare (fs, maxBlock, ctx.channels);
    r.prepareMs = std::chrono::duration<double, std::milli> (clock::now() - t0).count();

    const size_t n = (size_t) (fs * secondsPerSize);
    const auto noise = pinkNoise (n, 0.1);
    std::vector<float*> ptrs ((size_t) ctx.channels);

    auto timeBlocks = [&] (Buffer& buf, int block, std::vector<double>& times)
    {
        for (size_t pos = 0; pos + (size_t) block <= n; pos += (size_t) block)
        {
            for (int c = 0; c < ctx.channels; ++c) ptrs[(size_t) c] = buf[(size_t) c].data() + pos;
            const auto a = clock::now();
            d.process (ptrs.data(), ctx.channels, block);
            times.push_back (std::chrono::duration<double> (clock::now() - a).count());
        }
    };

    for (size_t bi = 0; bi < blockSizes.size(); ++bi)
    {
        if (ctx.cancelled()) return r;
        const int block = blockSizes[bi];
        d.reset();
        auto buf = spread (noise, Feed::Both, ctx.channels);
        std::vector<double> times;
        timeBlocks (buf, block, times);
        if (times.empty()) continue;
        const double budget = (double) block / fs;
        auto sorted = times;
        std::sort (sorted.begin(), sorted.end());
        PerfRow row;
        row.block = block;
        const double mean = std::accumulate (times.begin(), times.end(), 0.0) / (double) times.size();
        row.meanPct = 100.0 * mean / budget;
        row.p99Pct = 100.0 * sorted[(size_t) (0.99 * (double) (sorted.size() - 1))] / budget;
        row.maxPct = 100.0 * sorted.back() / budget;
        row.realtimeX = budget / std::max (mean, 1e-12);
        r.rows.push_back (row);
        ctx.report ((float) (bi + 1) / (float) (blockSizes.size() + 1));
    }

    // loud signal, then silence: decaying feedback paths can go denormal and slow down
    {
        d.reset();
        auto loud = spread (noise, Feed::Both, ctx.channels);
        std::vector<double> tl, ts;
        timeBlocks (loud, 256, tl);
        auto quiet = makeBuffer (ctx.channels, n);
        timeBlocks (quiet, 256, ts);
        auto median = [] (std::vector<double> v) { std::sort (v.begin(), v.end()); return v.empty() ? 0.0 : v[v.size() / 2]; };
        const double ml = median (tl), mq = median (ts);
        r.silenceRatio = ml > 0 ? mq / ml : 1.0;
    }
    r.ok = true;
    ctx.report (1.0f);
    return r;
}

//==================================================================================================================
// Loudness (ITU-R BS.1770) and stereo image
//==================================================================================================================
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    double process (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};

inline void kWeighting (double fs, Biquad& shelf, Biquad& hp)
{
    {   // high shelf, +4 dB at 1.68 kHz
        const double G = 3.999843853973347, Q = 0.7071752369554196, fc = 1681.974450955533;
        const double A = std::pow (10.0, G / 40.0), w0 = 2 * pi * fc / fs, al = std::sin (w0) / (2 * Q), c = std::cos (w0), sA = std::sqrt (A);
        const double a0 = (A + 1) - (A - 1) * c + 2 * sA * al;
        shelf.b0 = A * ((A + 1) + (A - 1) * c + 2 * sA * al) / a0;
        shelf.b1 = -2 * A * ((A - 1) + (A + 1) * c) / a0;
        shelf.b2 = A * ((A + 1) + (A - 1) * c - 2 * sA * al) / a0;
        shelf.a1 = 2 * ((A - 1) - (A + 1) * c) / a0;
        shelf.a2 = ((A + 1) - (A - 1) * c - 2 * sA * al) / a0;
    }
    {   // high-pass at 38 Hz
        const double Q = 0.5003270373238773, fc = 38.13547087602444;
        const double w0 = 2 * pi * fc / fs, al = std::sin (w0) / (2 * Q), c = std::cos (w0);
        const double a0 = 1 + al;
        hp.b0 = (1 + c) / 2 / a0; hp.b1 = -(1 + c) / a0; hp.b2 = (1 + c) / 2 / a0;
        hp.a1 = -2 * c / a0; hp.a2 = (1 - al) / a0;
    }
}

inline double integratedLufs (const Buffer& b, double fs)
{
    if (b.empty() || b[0].empty()) return -200;
    const size_t n = b[0].size();
    const size_t nch = std::min<size_t> (b.size(), 2);
    std::vector<std::vector<double>> sq (nch, std::vector<double> (n));
    for (size_t c = 0; c < nch; ++c)
    {
        Biquad s1, s2;
        kWeighting (fs, s1, s2);
        for (size_t i = 0; i < n; ++i) { const double v = s2.process (s1.process (b[c][i])); sq[c][i] = v * v; }
    }
    const size_t blk = (size_t) (fs * 0.4), hop = (size_t) (fs * 0.1);
    std::vector<double> blocks;
    for (size_t p = 0; p + blk <= n; p += hop)
    {
        double z = 0;
        for (size_t c = 0; c < nch; ++c)
        {
            double a = 0;
            for (size_t i = p; i < p + blk; ++i) a += sq[c][i];
            z += a / (double) blk;
        }
        blocks.push_back (z);
    }
    auto lufs = [] (double z) { return -0.691 + 10.0 * std::log10 (std::max (z, 1e-30)); };
    std::vector<double> g1;
    for (double z : blocks) if (lufs (z) > -70.0) g1.push_back (z);
    if (g1.empty()) return -200;
    const double rel = lufs (std::accumulate (g1.begin(), g1.end(), 0.0) / (double) g1.size()) - 10.0;
    double acc = 0; size_t cnt = 0;
    for (double z : g1) if (lufs (z) > rel) { acc += z; ++cnt; }
    return cnt ? lufs (acc / (double) cnt) : -200;
}

struct LoudnessResult
{
    bool ok = false;
    std::string error;
    double inLufs = -200, outLufs = -200, changeDb = 0;
    double outPeakDb = -200;
    double correlation = 1.0;      // output L/R correlation (input is mono, so 1.0 means the plugin kept it mono)
    double sideToMidDb = -200;     // output side level relative to mid
};

inline LoudnessResult measureLoudness (Dut& d, const Context& ctx, double rmsDb = -20.0, double seconds = 6.0)
{
    LoudnessResult r;
    const double fs = ctx.sampleRate;
    const size_t n = (size_t) (fs * seconds);
    const auto x = pinkNoise (n, fromDb (rmsDb));
    d.prepare (fs, ctx.blockSize, ctx.channels);
    d.reset();
    const size_t lat = (size_t) std::max (0, d.latencySamples());
    auto xp = x;
    xp.resize (n + lat, 0.0f);
    const auto in = spread (xp, Feed::Both, ctx.channels);
    auto out = runThrough (d, in, ctx.blockSize);
    for (auto& ch : out)
    {
        if (! allFinite (ch)) { r.error = "The plugin produced NaN or infinite samples"; return r; }
        ch.erase (ch.begin(), ch.begin() + (long) lat);
    }
    auto inTrim = in;
    for (auto& ch : inTrim) ch.resize (n);
    r.inLufs = integratedLufs (inTrim, fs);
    r.outLufs = integratedLufs (out, fs);
    r.changeDb = r.outLufs - r.inLufs;
    for (auto& ch : out) r.outPeakDb = std::max (r.outPeakDb, toDb (peakAbs (ch)));
    if (out.size() >= 2)
    {
        double sl = 0, sr = 0, slr = 0, mid = 0, side = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const double l = out[0][i], rr = out[1][i];
            sl += l * l; sr += rr * rr; slr += l * rr;
            mid += 0.25 * (l + rr) * (l + rr); side += 0.25 * (l - rr) * (l - rr);
        }
        r.correlation = (sl > 0 && sr > 0) ? slr / std::sqrt (sl * sr) : 0.0;
        r.sideToMidDb = 10.0 * std::log10 (std::max (side, 1e-30) / std::max (mid, 1e-30));
    }
    r.ok = true;
    return r;
}

//==================================================================================================================
// Null test
//==================================================================================================================
struct NullResult
{
    bool ok = false;
    std::string error;
    int offset = 0;                 // b is late by this many samples
    double depthDb = 0;             // residual RMS relative to a, as is
    double matchedDepthDb = 0;      // after the best single gain on b
    double matchGainDb = 0;
    double peakResidualDb = -200;
    std::vector<double> freq, residualDb;   // residual spectrum relative to a's spectrum (1/3-octave-ish smoothing)
};

inline int bestLag (const std::vector<float>& a, const std::vector<float>& b, int maxLag)
{
    const size_t F = nextPow2 (std::max (a.size(), b.size()) * 2);
    auto A = realFft (a, F), B = realFft (b, F);
    for (size_t k = 0; k < F; ++k) A[k] = std::conj (A[k]) * B[k];
    fft (A, true);
    int lag = 0; double best = -1;
    for (int l = -maxLag; l <= maxLag; ++l)
    {
        const double v = A[(size_t) ((l + (long) F) % (long) F)].real();
        if (v > best) { best = v; lag = l; }
    }
    return lag;
}

inline NullResult nullCompare (const std::vector<float>& a, const std::vector<float>& b, double fs, int maxLag = 8192, bool align = true)
{
    NullResult r;
    if (a.empty() || b.empty()) { r.error = "Nothing to compare"; return r; }
    r.offset = align ? bestLag (a, b, maxLag) : 0;
    const size_t start = (size_t) std::max (0, -r.offset);
    const size_t n = std::min (a.size(), b.size()) - (size_t) std::abs (r.offset);
    std::vector<float> aa (n), bb (n), diff (n);
    double ea = 0, eb = 0, eab = 0;
    for (size_t i = 0; i < n; ++i)
    {
        aa[i] = a[start + i];
        bb[i] = b[(size_t) ((long) (start + i) + r.offset)];
        ea += (double) aa[i] * aa[i]; eb += (double) bb[i] * bb[i]; eab += (double) aa[i] * bb[i];
    }
    if (ea <= 0) { r.error = "Reference is silent"; return r; }
    double ed = 0, edm = 0;
    const double g = eb > 0 ? eab / eb : 1.0;
    for (size_t i = 0; i < n; ++i)
    {
        diff[i] = aa[i] - bb[i];
        ed += (double) diff[i] * diff[i];
        const double dm = aa[i] - g * bb[i];
        edm += dm * dm;
        r.peakResidualDb = std::max (r.peakResidualDb, toDb (std::abs (diff[i])));
    }
    r.depthDb = 10.0 * std::log10 (std::max (ed / ea, 1e-30));
    r.matchedDepthDb = 10.0 * std::log10 (std::max (edm / ea, 1e-30));
    r.matchGainDb = toDb (std::abs (g));

    // residual spectrum, Welch averaged, smoothed onto log bands
    const size_t F = 8192;
    if (n >= F)
    {
        std::vector<double> pa (F / 2 + 1, 0.0), pd (F / 2 + 1, 0.0);
        for (size_t pos = 0; pos + F <= n; pos += F / 2)
        {
            const auto ma = amplitudeSpectrum (aa.data() + pos, F), md = amplitudeSpectrum (diff.data() + pos, F);
            for (size_t k = 0; k <= F / 2; ++k) { pa[k] += ma[k] * ma[k]; pd[k] += md[k] * md[k]; }
        }
        r.freq = logFrequencies (20.0, fs * 0.49, 120);
        for (size_t i = 0; i < r.freq.size(); ++i)
        {
            const double lo = r.freq[i] / std::pow (2.0, 1.0 / 12.0), hi = r.freq[i] * std::pow (2.0, 1.0 / 12.0);
            double sa = 0, sd = 0;
            for (size_t k = (size_t) (lo * F / fs); k <= std::min (F / 2, (size_t) (hi * F / fs) + 1); ++k) { sa += pa[k]; sd += pd[k]; }
            r.residualDb.push_back (10.0 * std::log10 (std::max (sd, 1e-30) / std::max (sa, 1e-30)));
        }
    }
    r.ok = true;
    return r;
}

// Runs the same pink-noise burst through two devices and compares them.
inline NullResult nullTest (Dut& a, Dut& b, const Context& ctx, View view = View::Left, double seconds = 3.0, double rmsDb = -18.0)
{
    const auto x = pinkNoise ((size_t) (ctx.sampleRate * seconds), fromDb (rmsDb));
    auto in = spread (x, Feed::Both, ctx.channels);
    for (auto& ch : in) ch.resize (ch.size() + (size_t) (ctx.sampleRate * 0.25), 0.0f);
    const auto ya = pick (measureRun (a, ctx, in), view);
    const auto yb = pick (measureRun (b, ctx, in), view);
    if (! allFinite (ya) || ! allFinite (yb)) { NullResult r; r.error = "NaN or infinite samples"; return r; }
    return nullCompare (ya, yb, ctx.sampleRate);
}

//==================================================================================================================
// Live signal: transfer function from whatever audio is playing (H1 estimator with coherence)
//==================================================================================================================
class LiveTransfer
{
public:
    void setup (double sampleRate, size_t fftSize = 8192, double averaging = 0.85)
    {
        fs = sampleRate; F = fftSize; avg = averaging;
        window = blackmanHarris (F);
        inBuf.assign (F, 0.0f); outBuf.assign (F, 0.0f);
        Sxx.assign (F / 2 + 1, 0.0); Syy.assign (F / 2 + 1, 0.0); Sxy.assign (F / 2 + 1, cplx (0));
        fill = 0; frames = 0;
    }

    void push (const float* in, const float* out, size_t n)
    {
        for (size_t i = 0; i < n; ++i)
        {
            inBuf[fill] = in[i]; outBuf[fill] = out[i];
            if (++fill == F) { analyse(); shiftHalf(); }
        }
    }

    int framesAnalysed() const { return frames; }
    double sampleRate() const { return fs; }

    // mag in dB, phase in degrees, coherence 0..1 at the given frequencies
    void read (const std::vector<double>& freqs, std::vector<double>& magDb, std::vector<double>& phaseDeg, std::vector<double>& coherence,
               std::vector<double>& inDb) const
    {
        magDb.resize (freqs.size()); phaseDeg.resize (freqs.size()); coherence.resize (freqs.size()); inDb.resize (freqs.size());
        for (size_t i = 0; i < freqs.size(); ++i)
        {
            // average the bins that fall inside this point's band
            const double lo = freqs[i] / std::pow (2.0, 1.0 / 48.0), hi = freqs[i] * std::pow (2.0, 1.0 / 48.0);
            size_t a = (size_t) std::floor (lo * (double) F / fs), b = (size_t) std::ceil (hi * (double) F / fs);
            a = std::clamp<size_t> (a, 1, F / 2); b = std::clamp<size_t> (b, a, F / 2);
            double sxx = 0, syy = 0; cplx sxy = 0;
            for (size_t k = a; k <= b; ++k) { sxx += Sxx[k]; syy += Syy[k]; sxy += Sxy[k]; }
            const cplx H = sxx > 1e-30 ? sxy / sxx : cplx (0);
            magDb[i] = toDb (std::abs (H));
            phaseDeg[i] = std::arg (H) * 180.0 / pi;
            coherence[i] = (sxx > 1e-30 && syy > 1e-30) ? std::norm (sxy) / (sxx * syy) : 0.0;
            inDb[i] = 10.0 * std::log10 (std::max (sxx / (double) (b - a + 1), 1e-30));
        }
    }

private:
    void analyse()
    {
        std::vector<cplx> X (F), Y (F);
        for (size_t i = 0; i < F; ++i) { X[i] = inBuf[i] * window[i]; Y[i] = outBuf[i] * window[i]; }
        fft (X); fft (Y);
        const double k = frames == 0 ? 0.0 : avg;
        for (size_t b = 0; b <= F / 2; ++b)
        {
            Sxx[b] = k * Sxx[b] + (1 - k) * std::norm (X[b]);
            Syy[b] = k * Syy[b] + (1 - k) * std::norm (Y[b]);
            Sxy[b] = k * Sxy[b] + (1 - k) * (std::conj (X[b]) * Y[b]);
        }
        ++frames;
    }
    void shiftHalf()
    {
        std::copy (inBuf.begin() + (long) (F / 2), inBuf.end(), inBuf.begin());
        std::copy (outBuf.begin() + (long) (F / 2), outBuf.end(), outBuf.begin());
        fill = F / 2;
    }

    double fs = 48000, avg = 0.85;
    size_t F = 8192, fill = 0;
    int frames = 0;
    std::vector<double> window;
    std::vector<float> inBuf, outBuf;
    std::vector<double> Sxx, Syy;
    std::vector<cplx> Sxy;
};

} // namespace dd
