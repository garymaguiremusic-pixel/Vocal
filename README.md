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

## Known limitations
- ARA playback does not resample. Takes must match the project sample rate.
  A region whose rate differs outputs silence and reports failure to the host.
- The ARA archive and plug-in state use format version 1. It may change until
  1.0 ships. After that, every change gets a migration step and a test.
