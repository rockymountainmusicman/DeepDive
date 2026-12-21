#pragma once

// The "device under test": whatever DeepDive measures. In the app it wraps a hosted VST3 (host/PluginDut.h);
// in the tests it is a small hand-written processor. The analyses only ever talk to this interface.

#include <vector>
#include <string>
#include <random>
#include <algorithm>
#include <functional>
#include <atomic>

namespace dd
{
using Buffer = std::vector<std::vector<float>>;   // [channel][sample]

inline Buffer makeBuffer (int channels, size_t samples) { return Buffer ((size_t) channels, std::vector<float> (samples, 0.0f)); }

struct Dut
{
    virtual ~Dut() = default;

    // Called before every measurement. Must leave the processor in a freshly reset state.
    virtual void prepare (double sampleRate, int maxBlockSize, int numChannels) = 0;
    virtual void reset() = 0;
    virtual void process (float* const* channels, int numChannels, int numSamples) = 0;

    virtual int  latencySamples() const { return 0; }          // what the plugin reports
    virtual double tailSeconds() const  { return 0.0; }         // what the plugin reports
    virtual std::string name() const    { return "Device"; }

    // Opaque state, for the state round-trip check. Return false if the device cannot save/restore.
    virtual bool saveState (std::string&)        { return false; }
    virtual bool loadState (const std::string&)  { return false; }

    // Parameters (normalised 0..1), for parameter sweeps.
    virtual int  numParameters() const                 { return 0; }
    virtual std::string parameterName (int) const      { return {}; }
    virtual float getParameter (int) const             { return 0.0f; }
    virtual void  setParameter (int, float)            {}
    virtual std::string parameterText (int, float) const { return {}; }
    virtual bool parameterIsSwitch (int) const         { return false; }   // on/off or a choice, not a knob
    virtual bool parameterIsBypass (int) const         { return false; }   // the plugin's (or host's) bypass switch
};

// Shared settings every measurement uses.
struct Context
{
    double sampleRate = 48000.0;
    int blockSize = 512;
    int channels = 2;
    std::atomic<bool>* cancel = nullptr;     // set to true to abandon a run
    std::function<void (float)> progress;    // 0..1

    bool cancelled() const { return cancel != nullptr && cancel->load(); }
    void report (float p) const { if (progress) progress (p); }
};

// Runs a whole buffer through the device in blocks of `block` samples. If randomBlocks is true, block sizes are
// random between 1 and `block` (seeded, so runs repeat), which catches plugins that depend on the host's block size.
inline Buffer runThrough (Dut& d, const Buffer& in, int block, bool randomBlocks = false, unsigned seed = 1234)
{
    Buffer out = in;
    const int nch = (int) out.size();
    if (nch == 0) return out;
    const size_t n = out[0].size();

    std::mt19937 rng (seed);
    std::uniform_int_distribution<int> dist (1, std::max (1, block));
    std::vector<float*> ptrs ((size_t) nch);

    size_t pos = 0;
    while (pos < n)
    {
        const int len = (int) std::min<size_t> (n - pos, (size_t) (randomBlocks ? dist (rng) : block));
        for (int c = 0; c < nch; ++c) ptrs[(size_t) c] = out[(size_t) c].data() + pos;
        d.process (ptrs.data(), nch, len);
        pos += (size_t) len;
    }
    return out;
}

// Convenience: prepare + reset + run.
inline Buffer measureRun (Dut& d, const Context& ctx, const Buffer& in, bool randomBlocks = false)
{
    d.prepare (ctx.sampleRate, ctx.blockSize, (int) in.size());
    d.reset();
    return runThrough (d, in, ctx.blockSize, randomBlocks);
}

} // namespace dd
