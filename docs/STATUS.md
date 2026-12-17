# Milestone status

## M0 Plan: done
See [PLAN.md](PLAN.md).

## M1 Skeleton: done
**Built**
- CMake project with pinned dependencies: JUCE 8.0.10, ARA SDK 2.2.0 and
  Catch2 3.7.1.
- `vocalcore` library (no JUCE) containing:
  - binary IO
  - versioned `StateContainer` with a migration chain
  - `EditDocument` (non-destructive edit state)
  - `Archive` (ARA archive codec)
  - `SnapshotSlot` (lock-free handoff to the audio thread)
- VST3 + ARA 2 audio effect:
  - Document controller with edit-cycle handling, versioned archive
    store/restore, and per-source and per-modification models.
  - Background loading of each take through ARA content readers.
  - Playback renderer that only copies from immutable snapshots (no
    allocation, no blocking locks).
  - Real-time mode pass-through with output gain.
  - Plug-in state saved through the versioned container.
- Resizable editor with knob groups. Every knob steps by 1.0, including
  mouse-wheel moves, and double-click resets it.
- Windows CI: MSVC build, unit tests, pluginval, and the ARA SDK test host.

**Tested**
- Unit tests: 9 cases, including a ThreadSanitizer-clean concurrency stress
  test of `SnapshotSlot`.
- pluginval at strictness 10: passes (Linux build, used as a compile and
  lifecycle check).
- ARA SDK test host, all 11 test cases: completes, exit code 0 (Linux build).
  It found two bugs, both now fixed: the missing factory information URL and
  the missing model shutdown.
- Windows/MSVC build, pluginval and the test host run in GitHub Actions.
- **Not yet done by hand:** loading the plug-in in Reaper or Studio One on
  Windows.

## M2 Shared analysis engine: done
**Built** (`core/analysis`, `core/dsp`, no JUCE)
- DSP primitives: radix-2 FFT, RBJ biquads, BS.1770-4 K-weighting for any
  sample rate, and LPC (Levinson-Durbin).
- Frame features on a 5 ms hop: level, K-weighted energy, LF share (<120 Hz),
  HF share (4.5–16 kHz), spectral flatness, and periodicity (Boersma
  normalised autocorrelation, 70–500 Hz).
- Loudness: momentary (400 ms) and short-term (3 s) LUFS on centred windows,
  so there is no lag; BS.1770 gated integrated loudness; and span loudness
  that excludes detected events.
- Voice activity: noise-floor estimate plus hysteresis.
- Segmentation: phrases (voiced material joined across gaps under 300 ms,
  extended over consonants but never over breaths), words (10 dB dips or
  silent gaps of 25 ms or more), syllables (4 dB dips). Unvoiced fragments
  merge into a neighbour.
- Detectors. Each event has a strength score, so the processing modules
  choose by sensitivity without re-analysing:
  - **sibilance:** HF share, unvoiced, 25–600 ms
  - **plosive:** sudden LF burst under 100 Hz that dominates the spectrum
  - **breath:** unvoiced and noise-like, judged on median level well below
    the voice, and not a consonant between voiced sounds
  - **click:** isolated LPC-residual spikes compared with their ±12 ms
    neighbourhood, so periodic glottal pulses are ignored; each click is
    tagged in-word or between-phrases
- `AnalysisEngine` with a thread-safe LRU cache keyed by (content hash,
  settings hash), explicit content invalidation, progress reporting and
  cancellation.
- Plug-in: the ARA load job runs the shared pass once per take, reports
  progress to the host, cancels on content change or shutdown, and
  invalidates the previous take's cache entry. Every module reads the result
  from the source snapshot.

**Tested** (20 test cases, 363 assertions, about 6 s)
- FFT against a naive DFT; K-weighting against the BS.1770 coefficient table;
  a −20 dBFS 997 Hz sine reads −23.0 LUFS at 44.1, 48 and 96 kHz; LPC
  whitening.
- A synthetic reference take at 44.1, 48 and 96 kHz. Every planted event is
  found at the right time with the right context:
  - the breath, the plosive and both sibilants (one 8 dB quieter)
  - the in-word and between-phrase clicks
  - the phrase and word boundaries
  - the 10 dB phrase loudness difference, measured to within ±1.5 LU
- No false clicks, plosives, breaths or sibilants on clean vowels at f0 of
  90, 150 and 330 Hz. Silence, steady noise, empty and very short inputs are
  all handled.
- Cache hits, settings misses, invalidation, new content after a one-sample
  change, monotonic progress, and cancellation.
- ARA SDK test host with analysis running: all 11 suites, exit code 0.
- Analysis speed: about 40× real time per core at 48 kHz (118 ms for 4.6 s).

**Limits to keep in mind**
- The detectors are tuned and verified on synthetic signals. Accuracy on real
  vocals still has to be measured on a labelled test set (PLAN risk 2).

## M3 ARA vocal leveler and editable gain curve: done
**Built**
- `core/level` (no JUCE): automatic gain curve from the shared analysis.
  - Speed picks the granularity: 0–33 levels phrases, 34–66 words,
    67–100 syllables. It also sets the transition time, from 500 ms down to
    20 ms.
  - One gain per segment = move toward Target, keep *Preserve* % of the
    segment's deviation from the take's median loudness, clamp to ±Range.
  - Gains are flat within segments. Raised-cosine transitions **end at the
    next onset**, so there is no lookahead lag.
  - Only phrase material is ever boosted. Breaths, sibilants, plosives,
    noise-floor hops, gaps and stray clicks are never boosted; cuts still
    apply. The boost fades out over 10 ms on the voice side.
- Gain edits as pure functions on the edit document, so they are undoable in
  M8:
  - **Draw** paints dB along the mouse path.
  - **Lock** freezes the current curve over a span. It survives setting
    changes.
  - **Reset** returns a span to automatic.
  - Overrides never overlap and meet the automatic curve with 20 ms
    crossfades.
- `core/render`: the take renderer applies the final curve with per-sample
  interpolated gain, which keeps it click-free. The original is never
  modified. Overrides are saved in the ARA archive.
- Plug-in:
  - **ARA targets:** the knobs and editor act on the host's selected regions,
    or on this instance's regions when nothing is selected.
  - **Knob sync:** two-way sync between the knobs and the selected take's
    edit document. Selecting another take loads its settings.
  - **Offline bounce:** the renderer waits for renders to finish, with the
    edit lock released between polls and a bounded budget.
  - **Take view:** waveform (original plus a levelled overlay), phrase bands,
    event markers, the automatic and final curves, shaded drawn and locked
    spans, and the Draw, Lock, Reset and Fit tools. Wheel scrolls;
    Ctrl+wheel zooms.
- Dev tool `EditorSnapshot` (`-DVOCAL_BUILD_DEV_TOOLS=ON`) renders the
  editor with a synthetic take to a PNG. CI uploads screenshots at 1200×720
  and 800×500.

**Tested** (28 test cases, 423 assertions)
- **Target:** after levelling, both phrases of the reference take (originally
  9 LU apart) re-measure within ±1 LU of the target.
- **Preserve:** 50 % keeps half the original contrast (±1 LU); 100 % keeps
  all of it (±0.5 LU).
- **Range:** gain is clamped to ±Range in both directions.
- **No boosting non-voice:** checked at speeds 0, 50 and 100 for breaths,
  sibilants, the plosive, the between-phrase gap, a loud click between
  phrases and trailing room noise. The click case was a real bug found from
  the editor screenshot; it now has a regression test.
- **No lag:** gain at a phrase onset is within 1 dB of its in-phrase value.
- **Click-free:** a 24 dB swing within one 5 ms hop changes gain by less than
  2 % per sample.
- **Edits:** draw, overlapping draws (splitting older strokes), lock
  surviving a target change, reset, and override serialisation.
- pluginval at strictness 10 and the ARA SDK test host (all 11 suites): pass.
