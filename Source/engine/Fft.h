#pragma once

// DeepDive analysis engine: a plain radix-2 FFT and spectrum helpers. No JUCE, so the engine and its tests build anywhere.

#include <cmath>
#include <complex>
#include <vector>
#include <cstddef>
#include <algorithm>

namespace dd
{
using cplx = std::complex<double>;

constexpr double pi = 3.14159265358979323846;

inline size_t nextPow2 (size_t n)
{
    size_t p = 1;
    while (p < n) p <<= 1;
    return p;
}

// In-place iterative FFT. a.size() must be a power of two. inverse = true also scales by 1/N.
inline void fft (std::vector<cplx>& a, bool inverse = false)
{
    const size_t n = a.size();
    if (n < 2) return;

    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }

    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = 2.0 * pi / (double) len * (inverse ? 1.0 : -1.0);
        const size_t half = len / 2;
        // twiddles computed once per stage (more accurate than repeated multiplication for big sizes)
        std::vector<cplx> tw (half);
        for (size_t k = 0; k < half; ++k)
            tw[k] = cplx (std::cos (ang * (double) k), std::sin (ang * (double) k));

        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < half; ++k)
            {
                const cplx u = a[i + k];
                const cplx v = a[i + k + half] * tw[k];
                a[i + k] = u + v;
                a[i + k + half] = u - v;
            }
    }

    if (inverse)
        for (auto& x : a) x /= (double) n;
}

inline std::vector<cplx> realFft (const std::vector<float>& x, size_t n)
{
    std::vector<cplx> a (n);
    for (size_t i = 0; i < std::min (n, x.size()); ++i) a[i] = x[i];
    fft (a);
    return a;
}

// 4-term Blackman-Harris: sidelobes under -92 dB, so harmonics 100 dB down are still readable.
inline std::vector<double> blackmanHarris (size_t n)
{
    std::vector<double> w (n);
    const double a0 = 0.35875, a1 = 0.48829, a2 = 0.14128, a3 = 0.01168;
    for (size_t i = 0; i < n; ++i)
    {
        const double t = 2.0 * pi * (double) i / (double) n;
        w[i] = a0 - a1 * std::cos (t) + a2 * std::cos (2 * t) - a3 * std::cos (3 * t);
    }
    return w;
}

inline double toDb (double amp, double floorDb = -200.0)
{
    return amp > 0.0 ? std::max (floorDb, 20.0 * std::log10 (amp)) : floorDb;
}

inline double fromDb (double db) { return std::pow (10.0, db / 20.0); }

// Amplitude spectrum (peak-calibrated: a full-scale sine reads 0 dB) with a Blackman-Harris window.
// Returns bins 0..n/2.
inline std::vector<double> amplitudeSpectrum (const float* x, size_t n)
{
    const auto w = blackmanHarris (n);
    double wsum = 0.0;
    for (auto v : w) wsum += v;

    std::vector<cplx> a (n);
    for (size_t i = 0; i < n; ++i) a[i] = (double) x[i] * w[i];
    fft (a);

    std::vector<double> mag (n / 2 + 1);
    for (size_t i = 0; i <= n / 2; ++i)
        mag[i] = std::abs (a[i]) * 2.0 / wsum;
    return mag;
}

// Energy of a sine around bin k: sum of squared bins over the window's main lobe (+-4 bins for BH4).
inline double toneEnergy (const std::vector<double>& mag, double bin, int halfWidth = 4)
{
    const int c = (int) std::lround (bin);
    double e = 0.0;
    for (int i = c - halfWidth; i <= c + halfWidth; ++i)
        if (i >= 0 && i < (int) mag.size()) e += mag[(size_t) i] * mag[(size_t) i];
    return e;
}

// Fold a frequency into 0..fs/2, the way sampling does.
inline double foldFrequency (double f, double fs)
{
    double r = std::fmod (f, fs);
    if (r < 0) r += fs;
    return r > fs / 2 ? fs - r : r;
}

} // namespace dd
