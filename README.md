# DeepDive

A plugin analyzer by Umberfield. Load any VST3 effect and DeepDive measures what it does to audio: frequency and phase response,
harmonics, aliasing, dynamics, latency and CPU. It also runs a **Checkup** that tells you what's wrong with a plugin, not just how
it measures. It comes as a standalone app, a VST3 (so you can use it inside your DAW) and a command-line runner for batch checks
and CI. Built with JUCE 8, like the other Umberfield plugins.

DeepDive is an independent design. It is not affiliated with or endorsed by any other plugin maker.

![DeepDive](docs/DeepDive.png)

## Build

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

* `build/DeepDive_artefacts/Release/VST3/DeepDive.vst3`: the plugin
* `build/DeepDive_artefacts/Release/Standalone/DeepDive(.exe)`: the app
* `build/DeepDiveCli_artefacts/Release/DeepDiveCli(.exe)`: the command-line runner

On Windows the standalone app supports **ASIO**: in Options > Audio/MIDI Settings, pick "ASIO" and then your interface's driver.
Every installed ASIO driver is listed (an SSL or PreSonus interface, ASIO4ALL and so on). "Windows Audio (Exclusive Mode)" is there
too, for low latency without an ASIO driver. The ASIO headers come with JUCE (8.0.11 or later) under GPLv3 or
Steinberg's proprietary licence: a closed-source release needs Steinberg's signed agreement.

On every push GitHub Actions builds Windows, macOS and Linux, runs the engine test, has DeepDive run a Checkup on itself, and makes
the Windows installer (`DeepDive-Setup.exe`, under the run's artifacts). The installer puts the VST3 in
`Common Files\VST3\Umberfield Audio`, and the app and `DeepDiveCli.exe` in `Program Files\DeepDive`.

## Using it

1. **Load plugin** (top left): browse for a `.vst3`, or pick from *Recent* or *Installed VST3* (the standard VST3 folders).
2. **Plugin window** opens the plugin's own editor. Turn its knobs: with **Auto** on, DeepDive measures again as soon as you let go.
3. Choose the tab, then **Run**. The top bar sets the sample rate and block size of the measurement, where the test signal goes
   in (L+R, left only, right only, side), which output you look at (left, right, mid, side) and the test level.
4. **Report** saves everything measured so far as an HTML page with charts (it opens in your browser) plus a JSON file.

On every chart: hover for exact values, drag up and down to move the scale, use the mouse wheel to zoom, double-click to reset.

DeepDive loads the plugin twice: the copy you see and hear, and a hidden copy for the measurements, which gets your current
settings before each run. So measuring never interrupts the audio, and the audio never disturbs a measurement.

### Tabs

* **Linear**: one log sweep gives the *magnitude*, *phase*, *group delay*, *impulse* and *step* response, the measured latency, and the
  *distortion* (2nd to 5th harmonic) across the whole band, all from the same sweep. Phase can be shown after the host's delay
  compensation (what you hear), with the impulse peak removed, or raw.
  * **Parameter sweep**: pick any parameter and a number of steps. DeepDive measures at each step and overlays the curves in
    colour, so you see an EQ band sweep or a drive control in one picture.
  * **Hold** keeps the current curves as faint references for before/after comparisons.
  * The panel shows gain at 1 kHz, deviation 20 Hz to 20 kHz, the -3 dB points, measured and reported latency (green if they agree),
    the largest group delay and the worst distortion.
* **Harmonics**: a steady tone (frequency slider) at the test level.
  * *Spectrum* with harmonic markers, *Harmonics* as bars (even in green, odd in orange), *THD vs frequency* (1/3-octave steps)
    and *THD vs level* (-60 to +12 dBFS).
  * The panel: THD, THD+N, noise, aliasing, even/odd balance, gain, and **IMD** (SMPTE 60 Hz + 7 kHz, and CCIF 19 + 20 kHz).
* **Dynamics**:
  * *Static curve*: a level staircase from -80 to +6 dBFS **and back down**. The way down is the improvement: it shows gate
    hysteresis and program-dependent behaviour that a one-way curve hides. DeepDive finds the bend (threshold), the ratio above it,
    and for gates the open and close levels.
  * *Gain change*: the same as gain against input level.
  * *Attack & release*: a level step (set both levels) and the gain over time, with attack and release times at 63 % and 90 %
    and the overshoot.
* **Aliasing**: loud tones from 1 kHz to 17.5 kHz with the aliased energy of each, plus a spectrogram of a chirp across the whole
  band, where aliases show as lines running the wrong way. Set the level to 0 dBFS for saturators.

  ![Aliasing](docs/Aliasing.png)
* **A/B Compare**: set **B** as a snapshot of the current settings, or as another plugin. Then change A and run: DeepDive aligns the two
  (any latency difference), and gives the **null depth** as is and gain-matched, the level difference, the residual across frequency,
  and both magnitude curves with their difference. Good for "did my change do anything?", for checking a rewrite still sounds
  the same, and for comparing your plugin with one you're modelling.
* **Live**: measures the plugin on real audio instead of test signals: the transfer function, phase and coherence of whatever is
  playing (from the host, the audio interface, pink noise, a sine, or a looped audio file). The curve fades where the music has little
  energy or the plugin isn't behaving linearly. Coherence shows how linear the plugin is on that material.
* **Performance**: CPU per block at 16 to 2048 samples (average and 99th percentile), instances per core at 128 samples,
  prepareToPlay time, and the CPU on silence after a loud signal (a sign of denormals).
* **Checkup**: 14 automatic tests, each Pass, Warn, Fail or Info with a plain explanation:

  | Test | What it catches |
  |---|---|
  | Silence in | hiss, hum or output with no input |
  | Extreme input | NaN/Inf or runaway output with +12 dBFS noise, DC, a Nyquist square wave and clicks |
  | Denormals | denormal numbers while a tail decays |
  | DC offset | DC added to the signal (a plugin's own DC blocker or low cut isn't mistaken for it) |
  | Reset | state that survives `reset()` (renders that don't repeat) |
  | Block size | output that depends on the host's buffer size (random blocks 1 to 512) |
  | Latency report | a reported latency that doesn't match the real delay (works for linear-phase and minimum-phase filters) |
  | Tail | a tail longer than the plugin reports (cut off on bounces) |
  | State recall | scrambles every parameter, loads the saved state and checks the sound comes back |
  | Sample rates | 44.1 to 192 kHz, with the latency at each |
  | Automation | every parameter jumping randomly every 64 samples. If it gets loud, the loudest settings are held still to tell a big gain range from a runaway |
  | Knob sweeps | the same with only the knobs moving; the switches are set at random once and then left alone, the way people automate (switch flips reset filters and can hide a blow-up) |
  | CPU | cost at the chosen block size |
  | Loudness | LUFS change on pink noise, and the L/R correlation of the output |

  If a plugin doesn't repeat itself (random noise, drift), the Block size and State recall tests say they can't judge exactly instead
  of failing it.

  ![Checkup](docs/Checkup.png)

### As a plugin in your DAW

Put DeepDive on a track instead of the plugin, load the plugin inside it, and the track's audio runs through the plugin as usual.
The **Live** tab then measures it on your actual mix, and every other tab still works from its test signals. DeepDive reports the
hosted plugin's latency to the DAW.

## Command line

```
DeepDiveCli <plugin.vst3> [--checkup] [--linear] [--harmonics] [--dynamics] [--aliasing] [--perf] [--loudness] [--all]
            [--sr 48000] [--block 512] [--channels 2] [--freq 1000] [--level -6] [--state preset.b64]
            [--html report.html] [--json report.json] [--strict]
```

With no measurement named it runs the Checkup. The exit code is 0 when everything passes, 1 when a check fails (or warns, with
`--strict`), 2 when the plugin can't be loaded. That makes it a test step for any Umberfield plugin's GitHub build, for example:

```yaml
      - name: DeepDive Checkup
        shell: bash
        run: path/to/DeepDiveCli build/GateKeeper_artefacts/Release/VST3/GateKeeper.vst3 --checkup --html checkup.html
```

## How it measures (short version)

* Linear: an exponential sine sweep (about 1.4 s), deconvolved against itself. The linear impulse response and each harmonic's
  impulse response come out at different times, so one sweep gives the frequency response and the distortion at every frequency.
* Tones land exactly on FFT bins (Blackman-Harris window), so harmonics 150 dB down are still readable; harmonics above Nyquist are
  followed to where they fold back to count aliasing.
* Static curves use a 100 ms window of whole cycles, so the level of the fundamental is exact.
* Loudness is ITU-R BS.1770 (K-weighted, gated).
* Live uses the H1 estimator (cross-spectrum over input auto-spectrum) with coherence, averaged over time.

## Code

* `Source/engine/` has every measurement, with no JUCE in it (`Measure.h`, `Checkup.h`, `Report.h`). `tests/EngineTest.cpp` checks
  them against small processors whose answers are known on paper: gain, filters, a linear-phase FIR, a delay with a wrong latency
  report, clippers, a compressor, a gate with hysteresis, and plugins with planted bugs (NaN, block-size dependence, leaky reset,
  unsaved parameter, denormals).
* `Source/host/` loads VST3s and wraps one as a device under test.
* `Source/ui/` and `Source/PluginEditor.cpp` are the interface; `cli/Main.cpp` is the command-line runner.

## Installing (Windows, Mac and Linux)

Every push builds all three on GitHub. Open the run under **Actions** and download from its artifacts:

- **DeepDive-Windows** (from *Build*): run `DeepDive-Setup.exe`. The VST3 goes to `C:\Program Files\Common Files\VST3\Umberfield Audio`, the app to
  `C:\Program Files\Umberfield Audio`, with a Desktop shortcut if you want one.
  A copy from before the Umberfield Audio folder is removed. The bare VST3 is in the download too.
- **DeepDive-Mac** (from *Build Mac*): open `DeepDive-Mac.pkg`, for Intel and Apple Silicon, macOS 11 or later. It installs the VST3, the Audio
  Unit (Logic, GarageBand), and the app in *Applications / Umberfield Audio* with a Desktop shortcut if you want one. It is not signed with an Apple developer account, so the first time macOS
  blocks it: open *System Settings > Privacy & Security* and click *Open Anyway*.
- **DeepDive-Linux** (from *Build*): unpack `DeepDive-Linux.tar.gz` and run `./install.sh`. The VST3 goes to `~/.vst3/Umberfield Audio`, the app to
  the applications menu, with a Desktop shortcut if you want one.
  `./install.sh --uninstall` removes it. Built on Ubuntu 24.04 (needs glibc 2.39 or later).
