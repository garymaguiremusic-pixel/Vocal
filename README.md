# Vocal (working title)

Vocal clean-up and leveling plug-in: **VST3 + ARA 2, Windows 10/11 x64**.

- **ARA mode** analyses the whole take offline and processes it event by event,
  with a full editor view.
- **Real-time mode** is a normal VST3 insert for tracking and mixing.

The plug-in is built as a VST3 **audio effect**. ARA only works on effects,
and an instrument has no audio input. See [docs/PLAN.md](docs/PLAN.md) §1.

| | |
|---|---|
| Plan, architecture, risks, open questions | [docs/PLAN.md](docs/PLAN.md) |
| Milestone status and what's tested | [docs/STATUS.md](docs/STATUS.md) |

## Controls
- Every knob steps in whole units of **1.0** (LUFS, dB or %), whether you
  drag, type or use the mouse wheel.
- One mouse-wheel notch moves exactly one step. Trackpad scrolling
  accumulates to whole steps.
- Double-click a knob to reset it.
- The editor window is freely resizable (800×500 up to 3840×2160), and its
  size is saved with the project.

### Workflow (both modes unless noted)
| Control | What it does |
|---|---|
| Undo / Redo (ARA) | Step back or forward through edits: knob moves, gain drawing, event bypasses and amounts, spectral selections. The tooltip names the step. Ctrl+Z, Ctrl+Shift+Z or Ctrl+Y |
| History (ARA) | A list of every step; click one to jump straight to it ("Start" = before the first edit) |
| A / B | Two complete sets of knob settings. Clicking the other letter switches to it; the first switch copies the current settings so you start from a match |
| A>B / B>A | Copies the active set over the other one |
| Delta | Hear only what is being removed. In ARA mode this is the original take minus the cleaned take, with the leveler and output gain divided back out, so you hear the breaths, clicks, sibilance and room that were taken out, not the level riding. A 10 ms crossfade switches it in and out without a click. The header shows **DELTA: REMOVED ONLY** while it is on |

- **Undo details:**
  - One drag, or a run of mouse-wheel notches on the same control less than
    1 s apart, is one undo step.
  - An edit that ends where it started is dropped.
  - The history keeps the last 200 steps for the whole project, across
    takes. Undoing a step applies to every take it touched (a knob move with
    several regions selected).
  - Deleting a take removes its steps.
  - The history lasts for the session. It is not saved in the project. The
    edits themselves are.
- **A/B:** knobs only. Gain drawing, event edits and spectral edits stay as
  they are. In ARA mode, switching applies the settings to the selected
  takes, and the switch is one undo step. Both sets are saved with the
  plug-in state.
- **Keys** (when the plug-in window has focus): G gain lane, S spectral lane, F fit.

### Take view (ARA mode)
- **Event strip** (top rows: breath, sibilance, plosive, click). Solid
  markers are processed; outlined ones are left alone (hatched = bypassed).
  - Click a marker to bypass it, or to bring it back. A click marker below
    the sensitivity threshold is forced on.
  - Right-click a marker for Automatic / Bypass / Always repair, amount
    presets, or Reset this event.
  - Mouse wheel over a breath, sibilance or plosive marker changes that
    event's amount by 1 % per notch (0–200 %).
  - Hover a marker to see what is done to it.
- **Gain lane:** Draw, Lock and Reset tools edit the leveler curve. The
  wheel scrolls; Ctrl+wheel zooms; double-click or Fit zooms to the whole
  take.
- The bright waveform is the processed take; the dim one is the original.

### Spectral editor (ARA mode, **Spectral** button)
For coughs, squeaks, chair creaks, buzz and other noises the automatic
modules don't catch.
- **Brush** paints a selection on the spectrogram; **Lasso** draws round one;
  **Erase** paints parts of selections away.
- Each new selection uses the current action:
  - **Attenuate** turns the selection down by the amount on the bar (−96 to
    0 dB, 1 dB steps; the mouse wheel moves one step).
  - **Interpolate** rebuilds the selection from the audio just before and
    after it. It only ever lowers.
- Hover a selection to see what it does. The wheel changes its attenuation
  by 1 dB. Right-click to switch the action, pick a preset or delete it.
- **After** shows the processed spectrogram instead of the original.
- Audio outside a selection's STFT frames (about ±21 ms around it) is left
  bit-identical. The edges are crossfaded by the overlapping frames, so
  there are no clicks.

### Clean-up
| Knob | What it does |
|---|---|
| Breath | Gain applied to detected breaths (dB), with 15 ms fades inside the breath |
| Sibilance | Gain on the band above 4 kHz during sibilants (ARA: split-band, zero-phase. Real-time: per STFT frame, crossover over one octave) |
| Plosive | High-pass on the pop only: cutoff 60–180 Hz, zero-phase, faded in and out |
| Word Click / Gap Click | Sensitivity for mouth clicks inside words / between phrases. 0 % repairs none. Repair is by linear-prediction interpolation |

### Restore
| Knob | What it does |
|---|---|
| De-reverb | Suppresses late room reverb (after ~50 ms) using the take's own reverb time, estimated blind and shown in the status line. Early reflections stay, so the voice keeps its body |
| Isolate | Reduces steady background noise (Wiener-style, noise learned from the gaps) and turns down bleed and noise between phrases (up to −12 dB, opening 40 ms ahead of each phrase) |

Both default to 0 %, which leaves the audio untouched. They are classical
DSP: no trained model, nothing to license. A learned mask can be added
behind the same interface later (see docs/PLAN.md §4).

### Real-time mode (insert)
When the host does not use ARA, the plug-in runs as a streaming insert. All
the knobs above apply, plus:

| Control | What it does |
|---|---|
| Sidechain (button) | The rider's target becomes the loudness of the sidechain input (a backing mix), so the vocal sits at a fixed level relative to the music |
| SC Offset | Vocal level relative to the sidechain, −12 to +12 dB. Real-time mode only |
| Delta (button) | Hear only what clean-up and restoration remove (the dry signal, delayed to match, minus the cleaned signal before the rider) |

- **Latency:** one fixed latency, reported to the host: 39.3 ms at 48, 96
  and 192 kHz, 41.2 ms at 44.1 kHz (an 18 ms de-click look-ahead plus one ~21 ms STFT frame).
  ARA mode reports 0 because playback is rendered ahead. Host bypass keeps
  the same delay, so the track stays in time.
- **Chain:**
  - **De-click:** linear-prediction repair, 18 ms look-ahead.
  - **STFT stage:** de-reverb, isolation, de-esser and breath gains, per bin
    and per frame.
  - **Plosive:** a high-pass on the detected pop only.
  - **Rider:** levels the voice. It never boosts gaps.
  - **Output gain.**
- **Look-ahead:** the detectors and the rider read the signal one full STFT
  frame ahead of the output, so their gain moves start before the event.
- **Room:** the room's reverb time is learned while playing ("learning..."
  until the first clean decay).
- **Display:** the last 8 s of input and output loudness, the target, rider
  gain and detected events. Next to them: meters, the room, noise floor,
  clicks repaired and the latency.
- **CPU:** about 3 % of one core at 48 kHz stereo and 6–8 % at 96 kHz
  (Release, Linux, x86-64). This is the same with restoration on. The
  **CPU** readout shows the plug-in's own load (time per block over the
  block's duration) and the peak of the last 2 s.
- **Bad input:** NaN or infinite samples from upstream are treated as
  silence, so they never get stuck in the processing.

## Installing (Windows 10/11 x64)
Every push to `main` builds the plug-in, runs the tests, pluginval and the
ARA test host, then commits the build to the **`builds-windows`** branch:

- **`Vocal-<version>-Windows-x64-Setup.exe`:** the installer. Run it, and
  close your DAW first. It installs `Vocal.vst3` to
  `C:\Program Files\Common Files\VST3\` and registers an uninstaller under
  Windows Settings > Apps.
- **`Vocal-VST3-ARA-Windows-x64-build-<commit>.zip`:** the same plug-in
  without an installer. Unzip `Vocal.vst3` into that folder.
- **`Vocal-Manual.pdf`:** the user manual (also in [docs/](docs/Vocal-Manual.pdf)
  and installed with the plug-in, under Start > Vocal).
- **`DAW_SETUP.txt`:** how to load it in Studio One, Cubase/Nuendo, REAPER,
  Cakewalk and other hosts.

**VST3 and ARA are one file.** ARA hosts (Studio One, Cubase/Nuendo,
REAPER, Cakewalk) offer Vocal as an ARA extension on a clip. Every VST3 host
can also load it as a real-time insert. Your DAW lists it once.

The installer is not code-signed yet, so Windows SmartScreen shows "Windows
protected your PC". Click **More info > Run anyway**. Signing needs a
code-signing certificate.

## Building on Windows

Requirements:
- Windows 10/11 x64
- Visual Studio 2022 with the *Desktop development with C++* workload
- CMake 3.25 or later
- Git

JUCE 8.0.10, the ARA SDK 2.2.0 and Catch2 are downloaded automatically at
configure time.

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
```

The plug-in is written to
`build\plugin\VocalPlugin_artefacts\Release\VST3\Vocal.vst3`. Copy that
folder to `C:\Program Files\Common Files\VST3\`, then rescan plug-ins in
your host.

- **Reaper:** add *Vocal* as take FX on a vocal item. Reaper uses ARA
  automatically for ARA-capable plug-ins.
- **Studio One:** right-click the event and choose *Vocal > Edit with Vocal*
  for ARA mode. Insert it on a track for real-time mode.

Useful CMake options:

| Option | Default | Purpose |
|---|---|---|
| `VOCAL_BUILD_PLUGIN` | ON | Build the JUCE plug-in. Turn it off to build only the DSP core. |
| `VOCAL_BUILD_TESTS` | ON | Build the `vocalcore` unit tests. |
| `VOCAL_SIDECHAIN_BUS` | ON | Declare the sidechain input. It is OFF only for ARA SDK test-host runs. |
| `VOCAL_PRODUCT_NAME`, `VOCAL_COMPANY_NAME`, `VOCAL_COMPANY_WEBSITE`, `VOCAL_MANUFACTURER_CODE`, `VOCAL_PLUGIN_CODE` | placeholders | Product identity (PLAN Q2). |
| `FETCHCONTENT_SOURCE_DIR_JUCE`, `FETCHCONTENT_SOURCE_DIR_ARA_SDK` | – | Use local checkouts for offline builds. |

### Continuous integration
`.github/workflows/windows.yml` runs on `windows-2022` with MSVC for every
push and pull request:
1. Release build, the unit tests, and **pluginval** at strictness 10. The
   built `.vst3` is uploaded as an artifact.
2. A Debug build with ARA API validation, checked by the **ARA SDK test host**
   across all its test cases: document lifecycle, content reading, cloning,
   archiving, rendering and more.

### DSP core on any platform
`core/` (`vocalcore`) is standard C++20 with no JUCE dependency, so its tests
also run on Linux and macOS:

```bash
cmake -S . -B build-core -DVOCAL_BUILD_PLUGIN=OFF && cmake --build build-core && ctest --test-dir build-core
```

## Layout
```
core/     vocalcore: DSP, analysis, edit model, versioned state (no JUCE, unit-tested)
plugin/   JUCE VST3/ARA plug-in: document controller, renderers, editor UI
docs/     plan and status
```

## Performance and reliability
- **ARA analysis:** about 1 s per minute of 48 kHz audio (frame features
  use up to 4 threads, with identical results on any machine). Rendering
  takes 0.05 s per minute, or 0.8 s with de-reverb/isolation on. Hover the
  status line to see the times for the shown take.
- **Benchmark:** `vocal_bench [seconds]` (built with `-DVOCAL_BUILD_DEV_TOOLS=ON`
  or `-DVOCAL_BUILD_BENCH=ON`) times every stage and the real-time chain.
  CI uploads its output as `benchmark`.
- **Saved state is never trusted:** ARA archives and plug-in state are
  checked and clamped on load. NaN, out-of-range values, damaged bytes and
  oversized lengths are rejected or fixed, never passed to the DSP. Files
  from a newer format version are refused, not guessed at.
- **Format compatibility:** `core/tests/golden/` holds state saved by
  format v1. Every build must load it to the same values.
- **Host testing:** see [docs/HOST_TESTING.md](docs/HOST_TESTING.md).

## Known limitations
- Real-time mode decides breaths and sibilants from about 21 ms of signal,
  not the whole take. Breath reduction starts about 40 ms into a breath, and
  unvoiced consonants are left alone. ARA mode is more precise.
- ARA playback does not resample. Takes must match the project sample rate.
  A region whose rate differs outputs silence and reports failure to the host.
- The ARA archive and plug-in state use format version 1, frozen by golden
  files. Any change bumps the version and adds a migration step and a new
  golden file.
- Not yet loaded by hand in a real DAW; see docs/HOST_TESTING.md.
- The undo history is not saved with the project (the edits are).
