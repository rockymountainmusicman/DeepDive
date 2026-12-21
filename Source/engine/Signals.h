#pragma once

// Test signals, and how a mono test signal is fed to (and read back from) a stereo plugin.

#include "Fft.h"
#include "Dut.h"
#include <cmath>
#include <random>

namespace dd
{
// How the test signal goes in.
enum class Feed { Both, LeftOnly, RightOnly, Side };
// Which output we look at.
enum class View { Left, Right, Mid, Side };

inline const char* feedName (Feed f)
{
    switch (f) { case Feed::Both: return "L+R"; case Feed::LeftOnly: return "Left only";
                 case Feed::RightOnly: return "Right only"; case Feed::Side: return "Side (L-R)"; }
    return "";
}
inline const char* viewName (View v)
{
    switch (v) { case View::Left: return "Left"; case View::Right: return "Right"; case View::Mid: return "Mid"; case View::Side: return "Side"; }
    return "";
}

inline Buffer spread (const std::vector<float>& x, Feed feed, int channels)
{
    Buffer b = makeBuffer (channels, x.size());
    if (channels == 1) { b[0] = x; return b; }
    for (size_t i = 0; i < x.size(); ++i)
    {
        float l = 0, r = 0;
        switch (feed)
        {
            case Feed::Both:      l = r = x[i]; break;
            case Feed::LeftOnly:  l = x[i]; break;
            case Feed::RightOnly: r = x[i]; break;
            case Feed::Side:      l = x[i]; r = -x[i]; break;
        }
        b[0][i] = l; b[1][i] = r;
        for (int c = 2; c < channels; ++c) b[(size_t) c][i] = 0.0f;
    }
    return b;
}

inline std::vector<float> pick (const Buffer& b, View v)
{
    if (b.size() == 1) return b[0];
    const size_t n = b[0].size();
    std::vector<float> y (n);
    for (size_t i = 0; i < n; ++i)
    {
        const float l = b[0][i], r = b[1][i];
        switch (v)
        {
            case View::Left:  y[i] = l; break;
            case View::Right: y[i] = r; break;
            case View::Mid:   y[i] = 0.5f * (l + r); break;
            case View::Side:  y[i] = 0.5f * (l - r); break;
        }
    }
    return y;
}

// Exponential (log) sine sweep, f1..f2 over `samples`, with short fades so the edges don't splatter.
inline std::vector<float> logSweep (double f1, double f2, size_t samples, double fs, double amp)
{
    std::vector<float> x (samples);
    const double T = (double) samples / fs;
    const double R = std::log (f2 / f1);
    const size_t fadeIn = std::min<size_t> (samples / 50, (size_t) (fs * 0.005));
    const size_t fadeOut = std::min<size_t> (samples / 100, (size_t) (fs * 0.002));
    for (size_t i = 0; i < samples; ++i)
    {
        const double t = (double) i / fs;
        double v = std::sin (2.0 * pi * f1 * T / R * (std::exp (t * R / T) - 1.0));
        if (i < fadeIn) v *= 0.5 - 0.5 * std::cos (pi * (double) i / (double) fadeIn);
        if (i >= samples - fadeOut) v *= 0.5 - 0.5 * std::cos (pi * (double) (samples - 1 - i) / (double) fadeOut);
        x[i] = (float) (amp * v);
    }
    return x;
}

// Frequency that lands exactly on an FFT bin, so a tone analysis has no leakage at all.
inline double snapToBin (double f, double fs, size_t fftSize)
{
    const double bin = std::max (1.0, std::round (f * (double) fftSize / fs));
    return bin * fs / (double) fftSize;
}

inline std::vector<float> sine (double f, double fs, size_t samples, double amp, double phase = 0.0)
{
    std::vector<float> x (samples);
    const double w = 2.0 * pi * f / fs;
    for (size_t i = 0; i < samples; ++i) x[i] = (float) (amp * std::sin (w * (double) i + phase));
    return x;
}

inline void fadeInPlace (std::vector<float>& x, size_t fadeIn)
{
    for (size_t i = 0; i < std::min (fadeIn, x.size()); ++i)
        x[i] *= (float) (0.5 - 0.5 * std::cos (pi * (double) i / (double) fadeIn));
}

// Pink-ish noise (Paul Kellet's filter), seeded so every run is identical. Scaled to `rms`.
inline std::vector<float> pinkNoise (size_t samples, double rms, unsigned seed = 7)
{
    std::mt19937 rng (seed);
    std::normal_distribution<double> nd (0.0, 1.0);
    std::vector<double> y (samples);
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    double acc = 0;
    for (size_t i = 0; i < samples; ++i)
    {
        const double w = nd (rng);
        b0 = 0.99886 * b0 + w * 0.0555179; b1 = 0.99332 * b1 + w * 0.0750759;
        b2 = 0.96900 * b2 + w * 0.1538520; b3 = 0.86650 * b3 + w * 0.3104856;
        b4 = 0.55000 * b4 + w * 0.5329522; b5 = -0.7616 * b5 - w * 0.0168980;
        y[i] = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362;
        b6 = w * 0.115926;
        acc += y[i] * y[i];
    }
    const double g = rms / std::sqrt (acc / (double) std::max<size_t> (1, samples));
    std::vector<float> x (samples);
    for (size_t i = 0; i < samples; ++i) x[i] = (float) (y[i] * g);
    return x;
}

inline std::vector<float> whiteNoise (size_t samples, double peak, unsigned seed = 11)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> ud ((float) -peak, (float) peak);
    std::vector<float> x (samples);
    for (auto& v : x) v = ud (rng);
    return x;
}

inline double rms (const std::vector<float>& x, size_t from = 0, size_t to = (size_t) -1)
{
    to = std::min (to, x.size());
    if (to <= from) return 0.0;
    double a = 0;
    for (size_t i = from; i < to; ++i) a += (double) x[i] * x[i];
    return std::sqrt (a / (double) (to - from));
}

inline double peakAbs (const std::vector<float>& x, size_t from = 0, size_t to = (size_t) -1)
{
    to = std::min (to, x.size());
    double p = 0;
    for (size_t i = from; i < to; ++i) p = std::max (p, (double) std::abs (x[i]));
    return p;
}

} // namespace dd
