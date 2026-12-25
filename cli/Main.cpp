// DeepDiveCli: the DeepDive measurements from the command line, for batch runs and CI.
//
//   DeepDiveCli <plugin.vst3> [--checkup] [--all] [--linear] [--harmonics] [--dynamics] [--aliasing] [--perf] [--loudness]
//               [--sr 48000] [--block 512] [--channels 2] [--state preset.b64]
//               [--html report.html] [--json report.json] [--strict]
//
// With no measurement flags it runs the Checkup. Exit code: 0 all good, 1 a check failed (or warned, with --strict),
// 2 the plugin couldn't be loaded.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include "../Source/host/PluginDut.h"
#include "../Source/engine/Report.h"
#include <iostream>

namespace
{
void usage()
{
    std::cout << "DeepDiveCli - plugin analyzer by Umberfield\n\n"
                 "  DeepDiveCli <plugin.vst3> [options]\n\n"
                 "  --checkup      health check (default when nothing else is asked for)\n"
                 "  --linear       frequency, phase, group delay, latency\n"
                 "  --harmonics    THD, THD+N, IMD at --freq (1000) and --level (-6 dBFS)\n"
                 "  --dynamics     static curve and attack/release\n"
                 "  --aliasing     aliasing tones and chirp\n"
                 "  --perf         CPU per block size\n"
                 "  --loudness     LUFS change and stereo image\n"
                 "  --all          everything\n"
                 "  --sr <hz>      sample rate (48000)      --block <n>  block size (512)   --channels <n> (2)\n"
                 "  --state <file> load a plugin state (base64, as saved by DeepDive) before measuring\n"
                 "  --html <file>  write an HTML report     --json <file> write a JSON report\n"
                 "  --strict       exit 1 on warnings too\n";
}

const char* mark (dd::Status s)
{
    switch (s) { case dd::Status::Pass: return "PASS"; case dd::Status::Warn: return "WARN"; case dd::Status::Fail: return "FAIL"; case dd::Status::Info: return "INFO"; }
    return "";
}
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;   // VST3 hosting needs the message manager
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (juce::String::fromUTF8 (argv[i]));
    if (args.isEmpty() || args.contains ("--help") || args.contains ("-h")) { usage(); return args.isEmpty() ? 2 : 0; }

    auto value = [&] (const char* key, const juce::String& def) { const int i = args.indexOf (key); return i >= 0 && i + 1 < args.size() ? args[i + 1] : def; };
    auto has = [&] (const char* key) { return args.contains (key) || args.contains ("--all"); };

    const juce::String path = args[0];
    dd::Context ctx;
    ctx.sampleRate = value ("--sr", "48000").getDoubleValue();
    ctx.blockSize = value ("--block", "512").getIntValue();
    ctx.channels = value ("--channels", "2").getIntValue();
    ctx.progress = [] (float) {};

    dd::PluginLoader loader;
    juce::String error;
    juce::PluginDescription desc;
    auto plugin = loader.load (juce::File::isAbsolutePath (path) ? path : juce::File::getCurrentWorkingDirectory().getChildFile (path).getFullPathName(),
                               ctx.sampleRate, ctx.blockSize, error, &desc);
    if (plugin == nullptr) { std::cerr << "Could not load the plugin: " << error << "\n"; return 2; }

    dd::PluginDut dut (*plugin);
    if (args.contains ("--state"))
    {
        const auto st = juce::File::getCurrentWorkingDirectory().getChildFile (value ("--state", "")).loadFileAsString().trim();
        if (! dut.loadState (st.toStdString())) std::cerr << "Warning: could not load the state file\n";
    }

    dd::Report rep;
    rep.pluginName = desc.name.toStdString();
    rep.pluginVendor = desc.manufacturerName.toStdString();
    rep.pluginVersion = desc.version.toStdString();
    rep.date = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M").toStdString();
    rep.sampleRate = ctx.sampleRate; rep.blockSize = ctx.blockSize; rep.channels = ctx.channels;

    std::cout << "DeepDive: " << desc.name << " (" << desc.manufacturerName << " " << desc.version << ") at "
              << ctx.sampleRate << " Hz, " << ctx.blockSize << " samples\n";

    const bool any = has ("--linear") || has ("--harmonics") || has ("--dynamics") || has ("--aliasing") || has ("--perf") || has ("--loudness");
    if (has ("--checkup") || ! any)
    {
        std::cout << "\nCheckup\n";
        rep.checkup = dd::runCheckup (dut, ctx);
        for (auto& it : rep.checkup->items)
            std::cout << "  " << mark (it.status) << "  " << juce::String (it.title).paddedRight (' ', 16) << it.value << "\n        " << it.detail << "\n";
    }
    if (has ("--linear"))
    {
        dd::LinearSettings s;
        rep.linear = dd::measureLinear (dut, ctx, s);
        if (rep.linear->ok) std::cout << "\nLinear: " << juce::String (rep.linear->gainAt1kDb, 2) << " dB at 1 kHz, latency measured "
                                      << juce::String (rep.linear->measuredLatency, 1) << " / reported " << rep.linear->reportedLatency << "\n";
        else std::cout << "\nLinear: " << rep.linear->error << "\n";
    }
    if (has ("--harmonics"))
    {
        dd::ToneSettings s;
        s.freq = value ("--freq", "1000").getDoubleValue();
        s.levelDb = value ("--level", "-6").getDoubleValue();
        rep.tone = dd::measureTone (dut, ctx, s);
        rep.imdSmpte = dd::measureImdSmpte (dut, ctx, s.levelDb);
        if (ctx.sampleRate > 44100) rep.imdCcif = dd::measureImdCcif (dut, ctx, s.levelDb);
        if (rep.tone->ok) std::cout << "\nHarmonics: THD " << juce::String (rep.tone->thdPct, 4) << " %, THD+N " << juce::String (rep.tone->thdnPct, 4)
                                    << " %, IMD SMPTE " << juce::String (rep.imdSmpte->imdPct, 4) << " %\n";
    }
    if (has ("--dynamics"))
    {
        rep.dynamics = dd::measureStatic (dut, ctx, {});
        rep.ballistics = dd::measureBallistics (dut, ctx, {});
        std::cout << "\nDynamics: bend at " << juce::String (rep.dynamics->thresholdDb, 1) << " dB, ratio " << juce::String (rep.dynamics->ratioAbove, 2)
                  << ", attack " << juce::String (rep.ballistics->attack63Ms, 1) << " ms, release " << juce::String (rep.ballistics->release63Ms, 1) << " ms\n";
    }
    if (has ("--aliasing"))
    {
        rep.aliasing = dd::measureAliasing (dut, ctx, {});
        std::cout << "\nAliasing: worst " << juce::String (rep.aliasing->worstAliasDbc, 1) << " dBc at " << juce::String (rep.aliasing->worstFreq, 0) << " Hz\n";
    }
    if (has ("--perf"))
    {
        rep.performance = dd::measurePerformance (dut, ctx);
        std::cout << "\nPerformance (one instance)\n";
        for (auto& r : rep.performance->rows)
            std::cout << "  " << juce::String (r.block).paddedLeft (' ', 5) << " samples: " << juce::String (r.meanPct, 2) << " % avg, "
                      << juce::String (r.maxPct, 2) << " % worst\n";
    }
    if (has ("--loudness"))
    {
        rep.loudness = dd::measureLoudness (dut, ctx);
        std::cout << "\nLoudness: " << juce::String (rep.loudness->changeDb, 2) << " dB LUFS change, L/R correlation " << juce::String (rep.loudness->correlation, 2) << "\n";
    }

    if (args.contains ("--html"))
    {
        auto f = juce::File::getCurrentWorkingDirectory().getChildFile (value ("--html", "DeepDive.html"));
        f.replaceWithText (dd::toHtml (rep));
        std::cout << "\nHTML report: " << f.getFullPathName() << "\n";
    }
    if (args.contains ("--json"))
    {
        auto f = juce::File::getCurrentWorkingDirectory().getChildFile (value ("--json", "DeepDive.json"));
        f.replaceWithText (dd::toJson (rep));
        std::cout << "JSON report: " << f.getFullPathName() << "\n";
    }

    int code = 0;
    if (rep.checkup)
    {
        const int fails = rep.checkup->count (dd::Status::Fail), warns = rep.checkup->count (dd::Status::Warn);
        std::cout << "\n" << (fails ? "Problems found" : "Checkup passed") << ": " << rep.checkup->count (dd::Status::Pass) << " pass, "
                  << warns << " warn, " << fails << " fail\n";
        if (fails > 0 || (args.contains ("--strict") && warns > 0)) code = 1;
    }
    plugin.reset();
    return code;
}
