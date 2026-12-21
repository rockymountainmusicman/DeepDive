#pragma once

// A hosted plugin as a DeepDive device under test.

#include "PluginHost.h"
#include "../engine/Dut.h"

namespace dd
{
class PluginDut : public Dut
{
public:
    explicit PluginDut (juce::AudioPluginInstance& p) : plugin (p) {}

    std::string name() const override { return plugin.getName().toStdString(); }

    // Chooses the closest layout the plugin accepts: the requested channel count, then stereo, then mono.
    void prepare (double sampleRate, int maxBlockSize, int numChannels) override
    {
        if (prepared && std::abs (sampleRate - lastRate) < 0.5 && maxBlockSize <= lastBlock && numChannels == lastChannels) { reset(); return; }
        runOnMessageThread ([&]
        {
            if (prepared) plugin.releaseResources();
            auto tryLayout = [&] (int ch)
            {
                auto layout = plugin.getBusesLayout();
                if (layout.inputBuses.isEmpty() || layout.outputBuses.isEmpty()) return false;
                const auto set = juce::AudioChannelSet::canonicalChannelSet (ch);
                layout.inputBuses.getReference (0) = set;
                layout.outputBuses.getReference (0) = set;
                for (int i = 1; i < layout.inputBuses.size(); ++i) layout.inputBuses.getReference (i) = juce::AudioChannelSet::disabled();
                return plugin.setBusesLayout (layout);
            };
            if (! tryLayout (numChannels)) if (! tryLayout (2)) tryLayout (1);
            plugin.setRateAndBufferSizeDetails (sampleRate, maxBlockSize);
            plugin.prepareToPlay (sampleRate, maxBlockSize);
            plugin.setNonRealtime (true);
        });
        lastRate = sampleRate; lastBlock = maxBlockSize; lastChannels = numChannels; prepared = true;
        mainIn = plugin.getMainBusNumInputChannels();
        mainOut = plugin.getMainBusNumOutputChannels();
        scratch.setSize (juce::jmax (1, plugin.getTotalNumInputChannels(), plugin.getTotalNumOutputChannels()), maxBlockSize);
        reset();
    }

    void reset() override { plugin.reset(); }

    void process (float* const* channels, int numChannels, int numSamples) override
    {
        scratch.clear (0, numSamples);
        // copy in: if the plugin is mono, it gets the left (or the mid of a stereo test signal)
        for (int c = 0; c < juce::jmin (mainIn, scratch.getNumChannels()); ++c)
        {
            if (c < numChannels) scratch.copyFrom (c, 0, channels[c], numSamples);
            else if (numChannels > 0) scratch.copyFrom (c, 0, channels[0], numSamples);
        }
        if (mainIn == 1 && numChannels >= 2)
        {
            scratch.copyFrom (0, 0, channels[0], numSamples, 0.5f);
            scratch.addFrom (0, 0, channels[1], numSamples, 0.5f);
        }
        juce::AudioBuffer<float> view (scratch.getArrayOfWritePointers(), scratch.getNumChannels(), numSamples);
        juce::MidiBuffer midi;
        plugin.processBlock (view, midi);
        for (int c = 0; c < numChannels; ++c)
        {
            const int src = juce::jmin (c, juce::jmax (0, mainOut - 1));
            if (mainOut == 0) juce::FloatVectorOperations::clear (channels[c], numSamples);
            else juce::FloatVectorOperations::copy (channels[c], scratch.getReadPointer (src), numSamples);
        }
    }

    int latencySamples() const override { return plugin.getLatencySamples(); }
    double tailSeconds() const override { return plugin.getTailLengthSeconds(); }

    bool saveState (std::string& out) override
    {
        juce::MemoryBlock mb;
        runOnMessageThread ([&] { plugin.getStateInformation (mb); });
        out = mb.toBase64Encoding().toStdString();
        return mb.getSize() > 0;
    }

    bool loadState (const std::string& s) override
    {
        juce::MemoryBlock mb;
        if (! mb.fromBase64Encoding (juce::String (s))) return false;
        runOnMessageThread ([&] { plugin.setStateInformation (mb.getData(), (int) mb.getSize()); });
        return true;
    }

    int numParameters() const override { return plugin.getParameters().size(); }
    std::string parameterName (int i) const override { auto* p = param (i); return p ? p->getName (64).toStdString() : std::string(); }
    float getParameter (int i) const override { auto* p = param (i); return p ? p->getValue() : 0.0f; }
    void setParameter (int i, float v) override { if (auto* p = param (i)) p->setValue (v); }
    bool parameterIsSwitch (int i) const override { auto* p = param (i); return p != nullptr && (p->isBoolean() || p->isDiscrete()); }
    bool parameterIsBypass (int i) const override { auto* p = param (i); return p != nullptr && p == plugin.getBypassParameter(); }
    std::string parameterText (int i, float v) const override
    {
        auto* p = param (i);
        return p ? (p->getText (v, 32) + " " + p->getLabel()).trim().toStdString() : std::string();
    }

    juce::AudioPluginInstance& instance() { return plugin; }
    bool hasAudioInput() const { return plugin.getBusesLayout().inputBuses.size() > 0; }

private:
    juce::AudioProcessorParameter* param (int i) const
    {
        const auto& ps = plugin.getParameters();
        return juce::isPositiveAndBelow (i, ps.size()) ? ps[i] : nullptr;
    }

    juce::AudioPluginInstance& plugin;
    juce::AudioBuffer<float> scratch;
    bool prepared = false;
    double lastRate = 0;
    int lastBlock = 0, lastChannels = 0, mainIn = 2, mainOut = 2;
};

} // namespace dd
