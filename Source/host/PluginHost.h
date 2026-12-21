#pragma once

// Loading VST3 plugins for DeepDive (the app, the plugin and the command-line runner share this).

#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>

namespace dd
{
// Runs f on the message thread and waits for it. Runs it straight away if we are already there.
inline bool runOnMessageThread (std::function<void()> f, int timeoutMs = 10000)
{
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (mm == nullptr || mm->isThisTheMessageThread()) { f(); return true; }
    auto done = std::make_shared<juce::WaitableEvent>();
    juce::MessageManager::callAsync ([f = std::move (f), done] { f(); done->signal(); });
    return done->wait (timeoutMs);
}

class PluginLoader
{
public:
    PluginLoader() { formats.addFormat (new juce::VST3PluginFormat()); }

    // Every .vst3 in the standard folders. Only file names: nothing is loaded, so a broken plugin can't crash the list.
    juce::StringArray findInstalled()
    {
        juce::StringArray out;
        for (auto* f : formats.getFormats())
            out.addArray (f->searchPathsForPlugins (f->getDefaultLocationsToSearch(), true, false));
        out.sortNatural();
        return out;
    }

    // Describes the plugins inside a .vst3 file (a file can hold more than one).
    juce::OwnedArray<juce::PluginDescription> describe (const juce::String& fileOrId)
    {
        juce::OwnedArray<juce::PluginDescription> found;
        for (auto* f : formats.getFormats())
            if (f->fileMightContainThisPluginType (fileOrId))
                f->findAllTypesForFile (found, fileOrId);
        return found;
    }

    std::unique_ptr<juce::AudioPluginInstance> create (const juce::PluginDescription& d, double sampleRate, int blockSize, juce::String& error)
    {
        return formats.createPluginInstance (d, sampleRate, blockSize, error);
    }

    // Loads the first effect in the file. Call on the message thread.
    std::unique_ptr<juce::AudioPluginInstance> load (const juce::String& fileOrId, double sampleRate, int blockSize,
                                                     juce::String& error, juce::PluginDescription* outDesc = nullptr)
    {
        auto found = describe (fileOrId);
        if (found.isEmpty()) { error = "No VST3 plugin found in " + fileOrId; return {}; }
        const juce::PluginDescription* pick = found[0];
        for (auto* d : found) if (! d->isInstrument) { pick = d; break; }
        if (outDesc != nullptr) *outDesc = *pick;
        return create (*pick, sampleRate, blockSize, error);
    }

    juce::AudioPluginFormatManager formats;
};

} // namespace dd
