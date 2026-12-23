#pragma once

#include "PluginProcessor.h"
#include "ui/Look.h"
#include "engine/Report.h"

namespace dd::ui { struct Tab; class PluginWindow; }

class DeepDiveEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit DeepDiveEditor (DeepDiveProcessor&);
    ~DeepDiveEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // --- used by the tabs ---
    using Work = std::function<std::function<void()> (dd::Context&, dd::PluginDut&)>;
    // Gives the probe the live plugin's current settings, then runs `work` on a background thread.
    // The function it returns runs on the message thread when the work is done.
    bool launch (const juce::String& what, Work work);
    bool isBusy() const { return busy; }
    void cancel() { cancelFlag = true; }
    dd::Context makeContext();
    dd::Feed feed() const;
    dd::View view() const;
    double levelDb() const { return level.getValue(); }
    double sampleRate() const;
    void showMessage (const juce::String& title, const juce::String& text);
    void refreshAll();

    DeepDiveProcessor& proc;

private:
    void timerCallback() override;
    void showLoadMenu();
    void loadFrom (const juce::String& path);
    void pluginChanged();
    void openPluginWindow();
    void exportReport();
    void selectTab (int);
    void saveUi();
    void jobFinished();

    dd::ui::Look look;
    juce::TextButton loadButton { "Load plugin" }, windowButton { "Plugin window" }, runButton { "Run" }, reportButton { "Report" };
    juce::Label nameLabel;
    juce::ComboBox rateBox, blockBox, feedBox, viewBox;
    juce::Slider level;
    juce::ToggleButton autoButton { "Auto" };
    juce::OwnedArray<juce::TextButton> tabButtons;
    std::vector<std::unique_ptr<dd::ui::Tab>> tabs;
    int current = 0;
    std::unique_ptr<dd::ui::PluginWindow> pluginWindow;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::StringArray installed;
    bool installedScanned = false;
    std::unique_ptr<juce::TooltipWindow> tooltips;

    // background job
    std::unique_ptr<juce::Thread> worker;
    std::atomic<bool> cancelFlag { false };
    std::atomic<float> progress { 0.0f };
    bool busy = false;
    juce::String busyText, statusText;

    // Which plugin the numbers on screen belong to. Every load or unload bumps pluginSerial: a measurement started
    // before it is thrown away when it finishes, so an old result can never show under a newly loaded plugin.
    struct Stamp { juce::String plugin, when, setup; };
    std::vector<Stamp> stamps;                  // one per tab: the plugin, time and setup of the result it shows
    int pluginSerial = 0;
    static constexpr int kIdBarHeight = 40;
    void paintIdentity (juce::Graphics&, juce::Rectangle<int>);
    int lastChange = -1;
    juce::uint32 lastChangeTime = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeepDiveEditor)
};
