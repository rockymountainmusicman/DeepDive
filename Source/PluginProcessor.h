#pragma once

// DeepDive: hosts one VST3 plugin and measures it.
//
// Two instances of the plugin are loaded. The "live" one is what you hear and what its editor controls: audio passes
// through it in processBlock (from the host, the audio interface, or DeepDive's own test signal), and the Live tab
// measures its transfer function from that audio. The "probe" one is only used for the offline measurements, on a
// background thread; before each run it is given the live instance's current state, so turning a knob in the plugin's
// window and pressing Run (or leaving Auto on) measures exactly what you hear. A third, optional instance is "B" for
// the A/B null test.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "host/PluginDut.h"

class DeepDiveProcessor : public juce::AudioProcessor, private juce::AudioProcessorListener
{
public:
    DeepDiveProcessor();
    ~DeepDiveProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "DeepDive"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==============================================================================================================
    // Hosting (message thread)
    bool loadPlugin (const juce::String& fileOrId, juce::String& error);
    void unloadPlugin();
    bool hasPlugin() const { return live != nullptr; }
    juce::AudioPluginInstance* getLive() { return live.get(); }
    juce::AudioPluginInstance* getProbe() { return probe.get(); }
    dd::PluginDut* getProbeDut() { return probeDut.get(); }
    const juce::PluginDescription& getDescription() const { return description; }
    juce::String getPluginPath() const { return pluginPath; }
    juce::StringArray getRecent() const { return recent; }
    dd::PluginLoader& getLoader() { return loader; }

    // Copies the live instance's state into the probe (and B, if B is a snapshot). Message thread, no job running.
    void syncProbe();

    // B for the null test: a snapshot of the current settings, or another plugin
    bool snapshotB();
    bool loadB (const juce::String& fileOrId, juce::String& error);
    dd::PluginDut* getBDut() { return bDut.get(); }
    juce::String getBName() const { return bName; }

    // How many times the live plugin's parameters or state changed (drives Auto re-runs)
    int getChangeCount() const { return changeCount.load(); }

    //==============================================================================================================
    // Live signal
    enum class Source { Input = 0, Pink, Sine, File };
    std::atomic<int> source { (int) Source::Input };
    std::atomic<float> generatorDb { -18.0f }, sineHz { 1000.0f };
    std::atomic<bool> bypassed { false };
    bool loadLoop (const juce::File&, juce::String& error);
    juce::String getLoopName() const { return loopName; }

    // Pulls up to `max` aligned (input, output) samples for the live transfer function; returns how many.
    int readLive (float* in, float* out, int max);
    double getCurrentRate() const { return currentRate; }

    // Saved with the session so the editor comes back as it was
    juce::ValueTree uiState { "UI" };

    std::function<void()> onPluginChanged;   // message thread

private:
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++changeCount; }
    void audioProcessorChanged (juce::AudioProcessor*, const juce::AudioProcessorListener::ChangeDetails&) override { ++changeCount; }
    void addRecent (const juce::String&);
    juce::File settingsFile() const;

    dd::PluginLoader loader;
    std::unique_ptr<juce::AudioPluginInstance> live, probe, bInstance;
    std::unique_ptr<dd::PluginDut> probeDut, bDut;
    juce::PluginDescription description;
    juce::String pluginPath, bName;
    bool bIsSnapshot = false;
    juce::StringArray recent;

    juce::CriticalSection liveLock;    // held while swapping the live instance
    juce::AudioBuffer<float> liveScratch;
    std::atomic<int> liveLatency { 0 };
    std::atomic<int> changeCount { 0 };
    double currentRate = 48000.0;
    int currentBlock = 512;

    // aligned input/output for the Live tab
    juce::AbstractFifo fifo { 1 << 17 };
    std::vector<float> fifoIn, fifoOut;
    std::vector<float> delayLine;      // delays the input by the plugin's latency
    int delayPos = 0;

    // generator
    juce::Random random;
    double pinkState[7] {};
    double sinePhase = 0;
    juce::AudioBuffer<float> loop;
    juce::String loopName;
    int loopPos = 0;
    juce::SpinLock loopLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeepDiveProcessor)
};
