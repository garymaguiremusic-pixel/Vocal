# M0 — Project plan

Working name: **Vocal** (placeholder for `[PluginName]`; one CMake variable,
`VOCAL_PRODUCT_NAME`, renames everything).

## 1. Decisions that differ from the brief

| Brief | Decision | Why |
|---|---|---|
| "VST3 Instrument" | Built as a VST3 **audio effect** (`Fx`), ARA 2 enabled | ARA 2 plug-ins attach to audio tracks/clips, and hosts (Reaper, Studio One, Cubase) only offer ARA for effects. A VST3 instrument has no audio input, so it could neither analyse a vocal take nor process one in real-time mode. This is open question Q1 below. |
| Windows only | The **shipping build** is Windows x64 / MSVC only, built in GitHub Actions on `windows-2022`. The DSP core also compiles on Linux (GCC/Clang) | The development container is Linux. Building the core here lets every DSP unit test run on each change. Linux is not a release target. |
| Catch2 *or* GoogleTest | **Catch2 v3** | Single dependency, fast build, good floating-point matchers. |

## 2. Architecture

```
            ┌──────────────────────── plugin/ (JUCE 8, VST3 + ARA 2) ──────────────────────────┐
 Host ARA ─▶│ DocumentController ──▶ AudioSourceModel ──▶ AnalysisScheduler (bg thread)       │
            │      │ edit cycles          │ (reads samples via ARA content reader on bg thread)│
            │      │ archive/restore      ▼                                                    │
            │      │                 SourceState (immutable snapshot, published by atomic ptr) │
            │      ▼                      │  analysis + edits + rendered output              │
            │ PlaybackRenderer ◀──────────┘  (audio thread: copy only, no locks/allocs)      │
            │ EditorRenderer / Real-time Processor (rider + RT clean-up chain)               │
            │ Editor UI: waveform/spectrogram, gain curve, event markers, history, A/B       │
            └────────────────────────────────────────┬───────────────────────────────────────┘
                                                     │ depends on (one way)
            ┌──────────────── core/ (vocalcore: C++20, std only, no JUCE/GUI) ───────────────┐
            │ dsp/      FFT, biquads, K-weighting, STFT, crossovers, LPC                     │
            │ analysis/ frame features, loudness, VAD, segmentation, breath/sibilance/      │
            │           plosive/click detectors, AnalysisEngine + cache                    │
            │ level/    gain-curve generator, user edits (draw/lock/reset), renderer        │
            │ repair/   plosive filter, de-click, event gain, spectral repair, de-reverb,   │
            │           isolation                                                        │
            │ realtime/ lookahead rider, RT clean-up chain                                 │
            │ model/    edit document, undo history, snapshots, versioned serialisation   │
            └───────────────────────────────────────────────────────────────────────────────┘
```

### ARA data flow
1. The host creates an audio source. The document controller records it and,
   once the host enables sample access, queues an analysis job.
2. The analysis thread reads the whole source through a host audio reader,
   mixes it to mono for analysis, and runs **one shared pass**. That pass gives
   K-weighted loudness, voice activity, phrase/word/syllable segments, and
   breath, sibilant, plosive and click events. Every module reads this one
   result.
3. The result is cached by (content hash, analysis-settings hash). Editing
   leveler or clean-up parameters does **not** re-run analysis. Only a
   content change from the host (`notifyAudioSourceContentChanged`) or an
   analysis-setting change invalidates it.
4. A render job applies the edit document (gain curve plus per-event repairs)
   to the original samples. It produces a processed copy, so editing is
   non-destructive. The copy is published as an immutable snapshot.
5. `PlaybackRenderer::processBlock` maps playback time to source time and
   copies from the latest snapshot. It never allocates or locks. Old snapshots
   are freed on the message thread after a grace period (epoch-based reclamation).

### Real-time safety
- Audio thread: no `new`/`delete`, no mutexes, no file or console IO.
- Cross-thread handoff uses atomic pointers to immutable snapshots plus
  single-producer/single-consumer (SPSC) FIFOs for parameter edits.
- All buffers are sized in `prepareToPlay`.
- A debug-only allocation guard (`RealtimeGuard`) asserts if the audio thread
  allocates. It is enabled in unit tests.

### State and versioning
- Plugin state and the ARA archive both start with a header: a magic number
  (`VOCL`), a format version and a payload size, followed by a binary
  key/value payload.
- `model/Migration` upgrades version N to N+1 step by step. Every version has
  a golden-file test (M9).

## 3. Folder structure

```
CMakeLists.txt            top level: options, deps, subdirs
cmake/                    dependency fetch (JUCE, ARA SDK, Catch2), warnings
core/                     vocalcore static library (no JUCE)
  include/vocalcore/…     public headers
  src/…                   implementation
  tests/…                 Catch2 unit tests, one file per module
plugin/                   JUCE ARA plug-in (VST3 only)
  src/ara/                document controller, playback/editor renderers
  src/ui/                 editor, knobs (1.0 step, mouse wheel), views
docs/                     plan, architecture notes
.github/workflows/        Windows build + tests + pluginval
```

## 4. Approach for de-reverb and isolation (M6)

| Option | Quality | CPU / latency | Licensing risk | Effort |
|---|---|---|---|---|
| **A. Classical DSP**: late-reverb spectral suppression (Lebart/Habets decay model with blind RT60 estimate), plus a Wiener-style isolation gain from a minimum-statistics noise estimate and the shared VAD | Good on moderate rooms and steady noise. Weak on loud bleed (drums, other voices) | Very low. STFT latency only (~21 ms at 48 kHz, 1024/256) | None: all our code | Medium |
| B. Small neural mask (CRN/GRU, ~1–3 M params) via ONNX Runtime, CPU | Much better on bleed and strong reverb | 2–8 % of one core offline; RT needs a smaller model. ONNX Runtime adds ~10 MB DLL | **High** unless we own the training data. Many public speech/noise corpora are non-commercial (or have mixed licences that need item-level audit) | High: training pipeline, data licensing, QA |

**Recommendation:** ship **A** in v1. Design the `repair/Isolation` and
`repair/Dereverb` interfaces so that a mask provider can be swapped in, then
add **B** in a later version, once you have a corpus licensed for commercial
training. That could be your own recordings, purchased stems or a commercial
licence. No third-party model weights are included.

## 5. Risks

1. **ARA host differences.** Reaper and Studio One differ in edit-cycle
   ordering, sample access timing and archive behaviour. Mitigation: a host
   test matrix in M9, and defensive handling of `isSampleAccessEnabled`.
2. **Detector accuracy on real vocals.** Synthetic tests show the logic works
   but do not prove accuracy. Mitigation: build a small labelled vocal test
   set that you own, and report precision/recall per detector.
3. **Spectral editor and de-reverb UI performance.** Large spectrograms on long
   takes need tiled, cached rendering. That is planned for M5.
4. **JUCE licence.** JUCE 8 is dual-licensed (AGPLv3 or commercial). Shipping
   a closed-source commercial plug-in needs a JUCE commercial licence.
5. **CI-only Windows verification.** The Windows binary is only built and
   pluginval-tested in CI. Loading it in Reaper/Studio One must be done by
   hand on a Windows machine.

## 6. Open questions for you

- **Q1** Should it be an effect (recommended; ARA needs one) or truly an
  instrument? (See §1.)
- **Q2** Final product name, company name, 4-character manufacturer and plugin
  codes, and bundle ID.
- **Q3** Do you hold a JUCE commercial licence (Indie/Pro)?
- **Q4** Code signing certificate and installer (Inno Setup / WiX)? Not in v1
  scope unless you want it.
- **Q5** For a later neural de-reverb/isolation, do you have, or can you buy,
  a training corpus licensed for commercial use?
- **Q6** Knob behaviour: every knob steps by exactly 1.0, as requested. That
  means percentages run 0–100 in 1 % steps and dB controls run in 1 dB steps.
  Should any controls (such as the loudness target) have finer 0.1 steps?

## 7. Milestones

M0 plan → M1 skeleton → M2 analysis → M3 leveler → M4 clean-up → M5 spectral
editor → M6 de-reverb/isolation → M7 real-time mode → M8 workflow/UI → M9
hardening. Each milestone ends with a summary of what was built and tested.
`docs/STATUS.md` records milestone status.
