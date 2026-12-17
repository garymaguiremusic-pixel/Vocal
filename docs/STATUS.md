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

## M4: Plosive, de-click, breath and sibilance processing (done)

**Built**
- `core/cleanup`: event-based clean-up, run before the leveler. Every module
  touches only its events plus short fades; all other samples stay
  bit-identical.
  - **Plosive:** zero-phase high-pass (60–180 Hz with amount) over the pop,
    with a 5 ms fade-in and a 20 ms fade-out.
  - **De-click:** the click span is rebuilt from forward and backward linear
    prediction (order up to 32, 10 ms+ of context each side), crossfaded
    across the gap. Separate sensitivities for clicks in words and between
    phrases map 0–100 % to a strength threshold (0 % = off).
  - **Breath:** gain with raised-cosine fades inside the breath, edges
    snapped to zero crossings (±2 ms).
  - **Sibilance:** split-band de-esser; zero-phase 4th-order 4 kHz low band,
    high band = x − low (perfect reconstruction), gain on the high band only.
  - `plan()` decides what happens to each event. The renderer and the
    editor both use it, so the markers always match the audio.
- **Per-event edits** (`EventOverride`): Automatic / Bypass / Force plus an
  amount of 0–200 %. They're anchored to the event span and re-attach to the
  most-overlapping event of the same type after re-analysis. Saved as new
  section 4 of the edit document. Format version is still 1: older readers
  skip unknown sections, and newer type/action values are dropped rather
  than misread.
- **Editor:** a four-row event strip with click, right-click menu, 1 % wheel
  steps and hover descriptions. The waveform overlay is now the rendered
  audio (peaks computed on the render thread). The status line shows
  processed/total per type. Preview mode renders through the core, so the
  snapshot tool exercises the real chain.

**Tested** (40 test cases)
- **De-click:** both reference clicks are gone on re-analysis and only the
  click spans change. A 40-sample burst on a 220 + 660 Hz signal is restored
  to within 0.02. Sensitivity 0 % keeps the in-word click. Force and Bypass
  overrides work.
- **Plosive:** energy below 100 Hz in the pop drops by more than 12 dB at
  44.1, 48 and 96 kHz. The following vowel changes less than 0.05 dB; nothing
  outside the pop plus its fades changes.
- **Breath:** −10 dB ±0.1 in the body of the breath. Per-sample gain step
  is under 0.01. A 50 % override gives −5 dB; Bypass is bit-identical.
- **De-esser:** high band −6 dB ±0.7 on the sibilant and nothing outside the
  sibilant spans. On a 300 Hz + 9 kHz test signal: 300 Hz unchanged
  (±0.1 dB), 9 kHz −12 dB ±0.5.
- **No new clicks:** with every module at maximum, re-analysis finds no
  click that wasn't in the original.
- Stereo is processed identically per channel. Cancellation works. Event
  overrides round-trip and re-attach after boundary moves.
- Leveler tests now measure the leveler alone. Lowering breaths also lowers
  their floor-level tails, which moves the re-analysed noise floor.
- pluginval at strictness 10: pass. ARA SDK test host: all suites, rc 0.
- **Windows CI (run 50035574272):**
  - Build, unit tests, pluginval and the ARA test host all passed.
  - The screenshot step then failed with 0xC0000142 (DLL init failed:
    Windows could not start the process). The GitHub upload and checkout
    clean-up actions failed straight after it, so the runner itself was in
    a bad state.
  - Re-checked by the next push.

## M5: Spectral editor (done)

**Built**
- `core/spectral`:
  - **STFT grid:** about 43 ms frames (2048 at 44.1/48 kHz, 4096 at
    88.2/96 kHz) with 75 % overlap and sqrt-Hann windows.
  - **Selections** are sets of grid cells (frame, bin range). They are
    rasterised from lasso polygons or brush strokes on a log-frequency axis,
    with union, subtract and erase.
  - **Attenuate:** fixed gain on the selected cells.
  - **Interpolate:** each selected cell's magnitude is rebuilt from the
    nearest unselected frames in the same bin (log-domain, up to ±32
    frames). It never raises a cell.
  - **Edges:** gains are softened by one bin. The renderer adds only the
    difference signal of edited frames, with exact window-sum normalisation
    (also at the take's edges). All other samples stay bit-identical.
  - **Display spectrogram:** 256 log-spaced rows from 40 Hz to Nyquist,
    8-bit levels.
  - Saved as edit-document section 5, so format version 1 is unchanged.
- **Render order:** event clean-up → spectral edits → leveler gain → output
  gain.
- **Plug-in:**
  - The original spectrogram is computed on the load thread; the processed
    one on the render thread. Both can be cancelled.
  - The take view has a Gain/Spectral lane switch, with Brush, Lasso and
    Erase tools, the Attenuate/Interpolate choice for new selections, an
    attenuation bar (1 dB steps, wheel = one step) and an After toggle.
  - Selections show as overlays with hover descriptions, 1 dB wheel edits
    and a right-click menu.
  - The spectrogram image is cached per view.
  - The status line moved to the header so the toolbar fits at 800 px.
- EditorSnapshot `spectral [after]` mode adds a squeak and a cough to the
  test take and selects them. CI uploads both spectral screenshots.

**Tested** (50 test cases)
- **Grid:** sizes at 44.1, 48 and 96 kHz.
- **Lasso:** a rectangle gives exactly frames 47–93 × bins 43–85; a triangle
  narrows towards its apex.
- **Brush:** covers a disc (0.38 octave in, 1 octave out) and a long stroke
  leaves no gaps. Union, subtract and erase are correct.
- **Attenuate:** a 5 kHz squeak under a 1 kHz tone drops more than 25 dB.
  The 1 kHz tone changes less than 0.1 dB, and every sample outside the
  edited frames is bit-identical.
- **Fades:** attenuating part of a steady buzz by 30 dB changes level by
  less than 3 dB per 1 ms block.
- **Interpolate:** a +26 dB cough over a noise bed comes back to within 3 dB
  of the bed. A quiet stretch between loud ones is not raised.
- Edits for another rate's grid are ignored. Stereo is processed the same
  per channel. Cancellation works.
- **Spectrogram:** a 1 kHz tone at −6 dBFS reads −6 ±1.5 dB in the right
  row, and the axis mapping round-trips.
- Spectral edits round-trip through the edit document.
- Fixed a start-up race in the SnapshotSlot stress test: it flaked once
  under load with 0 reads.
- pluginval at strictness 10: pass. ARA SDK test host: all suites, rc 0.

## M6: De-reverb and vocal isolation (done)

**Built**
- `core/restore`: STFT 1024/256 at 48 kHz (~21 ms, 75 % overlap,
  sqrt-Hann). Gains are estimated from the mono mix and applied to every
  channel, so the stereo image is kept.
  - **Blind RT60:** free decays are found in the analysis level track (peak,
    then a falling run until the next onset). The −5 to −30 dB part is
    fitted, and the take's estimate is the median decay.
  - **De-reverb:** Habets' recursive reverberant-PSD model, with κ set for a
    direct-to-reverberant ratio of about 0 dB (it can't be measured blind).
    The late part (after 50 ms) is removed by power subtraction:
    gain = √(1 − μ·late/|X|²), μ = 1 + amount, floor −24 dB × amount.
  - **Isolation:**
    - **Noise estimate:** a noise PSD from the frames outside voice
      activity, tracked by minimum statistics (1.5 s, 8 sub-windows).
    - **Gain:** decision-directed Wiener, floor −24 dB × amount.
    - **Between phrases:** a further smoothed reduction of up to −12 dB.
      Activity is widened by 40 ms before and 60 ms after each phrase, so
      onsets and endings are kept.
  - **Smoothing:** frequency smoothing only fills holes and never lowers a
    peak. A plain 3-tap average cost harmonics 5 dB; the tests found it.
    Gain falls by at most 3 dB per frame.
  - **Mask interface:** `MaskEstimator` lets a learned mask (trained only on
    commercially licensed data) replace the DSP estimator.
  - **Settings:** saved as edit-document section 6. At 0 % the processing
    is skipped and the audio is bit-identical.
- **Render order:** restore → event clean-up → spectral edits → leveler →
  output.
- **Analysis v2:** the noise-floor cap (median − 20 dB) no longer drops below
  the 5th percentile. Before, a steady noise bed that filled half the take
  read as voice activity everywhere. The algorithm version bump invalidates
  cached v1 analyses.
- **Plug-in:**
  - De-reverb and Isolate knobs in a Restore group (0–100 %, 1 % steps,
    wheel).
  - The status line shows the estimated room RT60, or "room: dry".
  - Knob label and value text now scale with knob size, so all twelve
    fit at 800×500.

**Tested** (56 test cases)
- **RT60 estimate** on synthetic rooms: 0.4 s → 0.41, 0.8 → 0.78,
  1.2 → 1.08. A dry take reads under 0.2 s or gives no estimate.
- **De-reverb at 100 %** (room RT60 0.8 s):
  - Tails 0.15–0.6 s after each phrase drop 8–13 dB.
  - The measured RT60 drops from 0.84 to 0.30 s.
  - The sung part keeps its level within 3 dB.
  - SNR against the dry take plus early reflections improves by 1 dB. This
    is the limit of magnitude-domain suppression under steady notes: the
    reverb shares the harmonics' bins with scrambled phase. It is
    documented in the test.
- **Isolation at 100 %** (noise at −48 dBFS):
  - Noise between phrases drops 35 dB.
  - SNR against the clean take rises from 19.5 to 27.4 dB.
  - Voice level is within 1.5 dB.
  - No clicks on re-analysis.
- **Reconstruction:** at 0 % the output is bit-identical. A unity custom
  mask reconstructs to within 1e-5; a 0.5 mask gives exactly −6 dB on both
  channels. Cancellation works. Settings round-trip.
- **Speed:** a 61 s stereo take renders in 0.91 s with restoration and
  0.06 s without. Analysis takes 1.7 s, single-threaded, Release build.
- pluginval at strictness 10: pass. ARA SDK test host: all suites, rc 0.

## M7: Real-time mode (done)

**Built**
- **`core/rt/RealtimeChain`:** the whole chain as a streaming insert, with one
  fixed latency of 18 ms de-click look-ahead plus one STFT frame (39.3 ms at
  44.1, 48 and 96 kHz). Stages:
  - **A. De-click:**
    - **Residual:** an LPC residual of the mono mix, with coefficients from
      the last 30 ms, updated every 10 ms.
    - **Detection:** isolated residual peaks against their ±12 ms
      neighbourhood, the same rule as offline. The thresholds are the Word
      Click and Gap Click sensitivities, chosen by live voice activity.
    - **Repair:** linear-prediction interpolation on every channel, before
      the audio leaves the look-ahead buffer.
  - **B. STFT** (the M6 grid, 1024/256 at 48 kHz):
    - **Detectors** read each frame's level, high-band ratio and
      periodicity:
      - Periodicity is a zero-padded autocorrelation corrected by the
        window's own (Boersma).
      - The online noise floor is a 5 s minimum that rises at most 2 dB/s
        and ignores digital silence and the empty pipeline.
      - The typical voiced level is the mean of the first 0.2 s of voiced
        frames, then an asymmetric tracker.
    - **Gains per bin:** de-reverb and isolation gains, the sibilance gain
      above the crossover and the breath gain. Each event is decided from
      the frame it applies to, so the gains line up with it and crossfade
      through the overlap-add.
    - **Room:** an online RT60 tracker (the same rules as the offline
      estimate, median of the last 15 decays) retunes de-reverb as it
      learns the room.
  - **C. Plosive:** a 4th-order high-pass faded in on detected pops. The pops
    are found from 1 ms low-frequency blocks of stage A's output, a full
    frame ahead of C.
  - **Rider:** K-weighted voice level, measured only on clean voiced frames
    (not breaths, sibilants or plosives). It follows the Leveler knobs: the
    target, a ±range limit, smoothing set by Speed, and Preserve dynamics.
    - **Gaps:** it is never boosted. Gain falls to ≤ 0 dB within ~30 ms.
    - **Sidechain:** the target becomes the sidechain loudness + SC Offset.
  - **Delta:** delayed dry minus cleaned signal, with a 10 ms crossfade on
    toggle.
  - **Meters:** lock-free atomics for the UI.
- **Restoration refactor:** `restore::DspEstimator` is now public:
  - `prepareStreaming()` sets it up without an analysis.
  - `setAmounts()` and `setRt60()` change it live.
  - The offline output is unchanged; all M6 tests pass as before.
- **Allocation-free building blocks:** `dsp::lpcCoefficientsInto`, and
  `cleanup::interpolateGap` with a `GapScratch`. The offline functions now
  use them.
- **Plug-in:**
  - **Processing:** `processRealtime` runs the chain.
  - **Latency:** `prepareToPlay` reports it, and binding to ARA resets it
    to 0.
  - **Host bypass:** delays the input by the same latency.
  - **Sidechain:** the bus feeds the rider when it is enabled.
  - **Parameter reads:** through cached atomics.
  - **New parameter:** SC Offset (−12 to +12 dB, shown only in real-time
    mode).
  - **New editor view:** an 8 s loudness, target and rider-gain history,
    event lanes, IN/OUT/VOICE/SC/RIDER meters, and room, noise-floor,
    clicks, sidechain and latency readouts. Sidechain and Delta buttons.
- **Snapshot tool:** `editor_snapshot <png> [w h] realtime` runs the
  processor as an insert on 8 s of phrases with a backing mix, and renders
  the view. CI produces it as well.

**Tested** (66 test cases: 10 new, all real-time)
- **Pure delay:** with neutral settings, the output is the input delayed by
  the reported latency (within 1e-5) at 44.1, 48 and 96 kHz, in stereo.
- **No heap calls:** a global operator new/delete counter records 0
  allocations and frees in `process()`, `setSettings()` and `meters()`.
  This holds at 3 rates, with restoration, sidechain and delta on, and with
  settings changing every block.
- **Block size:** 64, 512 and random 1–3000 sample blocks give bit-identical
  output.
- **Clean-up on the reference take** (at 3 rates):
  - Breath −10 dB and sibilance −4 dB, the full settings.
  - Plosive low end −12 to −19 dB.
  - Vowels within 0.5 dB.
  - Both test clicks repaired; re-analysis finds no strong clicks.
- **Rider:** phrases 9.2 dB apart end 0.8 dB apart, both within 2 dB of the
  target. Gaps come out lower than the input, never higher.
- **Sidechain:** the backing mix rises 6 dB and the vocal follows by +5.1 dB.
  The sidechain meter matches its loudness within 1.5 dB.
- **Isolation 100 %:** gap noise −35 dB, voice within 1.5 dB.
- **De-reverb 100 %** (room RT60 0.8 s):
  - The online estimate settles at 0.80 s.
  - Tails drop 9–11 dB once the room is learned.
  - Phrase level is within 3 dB.
- **Delta:** silent over untouched vowels (< −80 dB). It carries the
  removed breath.
- **Online RT60 tracker:** within 20 % for 0.4, 0.8 and 1.5 s decays.
- **CPU** (Release, Linux): 2.8 % of one core at 48 kHz stereo, 6 % at
  96 kHz.
- **Plug-in checks:**
  - pluginval at strictness 10: pass. This covers real-time processing at
    44.1, 48 and 96 kHz with blocks of 64–1024 samples.
  - ARA SDK test host: rc 0.
  - Editor snapshots at 1200×720 and 800×500 in both modes checked by eye.

## M8: Workflow (undo history, A/B, delta listen, UI polish)

**Built**
- **Core (JUCE-free, tested):**
  - `vc::EditHistory`: whole-document before/after snapshots per take.
    - Merges a gesture (same key, < 1 s apart) into one step.
    - Drops no-op edits and steps that return to where they started.
    - Redo branch, jump to any step, 200-step limit, forget a deleted take.
  - `vc::ABCompare`: two named sets of knob values. The first switch copies
    the current set. Copy active → other.
  - `vc::render::LinearGain` (shared by `applyGainCurve`) and `renderDelta`:
    delta = original − processed ÷ applied gain, so leveling is not heard.
- **ARA:**
  - `DocumentController::applyEdit / undo / redo / jumpTo`. All edits go
    through it: knob sync from the timer, gain drawing, event edits,
    spectral edits. Each step has a readable label ("Draw gain",
    "Breath Gain -12 dB", "Edit breath at 1.32 s").
  - The history revision is polled by each plug-in instance, so undo
    updates the knobs. This replaced a ChangeBroadcaster, which asserted
    when the ARA test host bound the instance off the message thread.
  - Delta in the playback renderer, with a per-sample 10 ms ramp. Folded
    extra channels get it too.
- **Plug-in:** A/B saved in the plug-in state (an "AB" child of the
  versioned state).
- **Editor:**
  - Toolbar: Undo, Redo, History menu (ARA), A, B, A>B (both modes),
    Delta (both modes).
  - Tooltips name the next undo/redo step.
  - A "DELTA: REMOVED ONLY" badge in the header.
  - Shortcuts: Ctrl+Z, Ctrl+Shift+Z / Ctrl+Y, G, S, F.
  - The spectral tools move to a second toolbar row below 1080 px wide, so
    nothing is squeezed at 800×500.
- **Snapshot tool:** `realtime delta` option. CI renders it.

**Tested** (71 test cases: 5 new)
- **History:**
  - Undo/redo round trips.
  - Wheel notches merge into one step; a new key or a pause starts a new one.
  - Returning to the start drops the step.
  - Multi-take steps, jump to any position, forget a take, the 200-step
    limit.
- **A/B:** first switch copies, values persist per slot, unknown IDs keep
  their value, copy to other.
- **Delta:** with only the leveler active, delta is silent (< −100 dB) even
  with a large gain curve. With breath reduction on, it carries the breath (within 0.5 dB) and stays silent over the vowels.
- **Plug-in checks:**
  - pluginval strictness 10: pass.
  - ARA SDK test host: rc 0, only the known Models.cpp:70 assertions.
  - Snapshots checked by eye: ARA gain and spectral lanes at 800×500 and
    1200×720, real-time with and without delta.
- **Not tested by automation:** clicking through undo in a real host. The
  ARA test host does not edit.

**Fix after M8:** MSVC failed to compile the inherited `DocumentController`
constructor (incomplete `juce::Timer::TimerThread`). It is now defined out of
line. CI run 50079100301: all jobs green.

## M9: Hardening

**Built**
- **Performance:**
  - `vocal_bench` times each analysis stage, rendering, the display
    spectrogram and the real-time chain (3 rates × 3 block sizes).
  - Profiling showed frame features take about 80 % of analysis time.
    - Frames are now split over up to 4 threads. Each thread has its own
      FFT scratch, chunks have even sizes, and progress and cancel run
      only on the calling thread.
    - Pitch autocorrelation does two hops per complex FFT.
  - Result: analysis per minute at 48 kHz went from 1.55 s to about 0.95 s,
    and from 4.2 s to 2.3 s at 96 kHz (4-core container; timings are
    noisy). Results do not depend on the thread count (tested).
- **CPU and latency reporting:**
  - CPU readout (load plus 2 s peak) in the real-time view, measured
    lock-free in `processBlock`.
  - ARA status tooltip: take length and rate, load + analysis time, last
    render time, latency 0.
  - The editor never had a `TooltipWindow`, so no tooltip had ever shown.
    Added.
- **Robustness:**
  - The real-time chain treats NaN/Inf input as silence. Before this, one
    NaN block silenced the plug-in for good (found by a new test).
  - ARA source audio is cleaned the same way before analysis.
  - `EditDocument` loading:
    - Lengths are checked against the bytes left before allocating; a
      corrupt count used to be able to request 256 MB.
    - Every value is clamped to the control range; NaN falls back to the
      default.
    - Invalid spectral grids and spans are dropped.
  - Plug-in state loading only accepts what it knows: ASCII XML, known
    PARAM ids with finite values clamped to range, A/B values the same, and
    the editor size clamped to 800×500–3840×2160. Before this, a NaN value
    reached the parameter (found by a new test).
- **Test infrastructure:**
  - **Real gap found:** `enable_testing()` was only in `core/`, so the CI
    "Unit tests" step ran **0 tests** on every earlier push. The core tests
    had only ever been run on Linux. Fixed, and CI now fails if no tests
    are found.
  - New `VocalPluginTests` (Catch2, the real processor) is registered with
    ctest.
  - CI runs the benchmark and uploads it.
- **Docs:** docs/HOST_TESTING.md lists the automated checks and a manual
  checklist for Studio One, Cubase, REAPER and Cakewalk, plus non-ARA
  hosts.

**Tested**
- **Core:** 81 test cases, all pass. 10 are new:
  - golden v1 edit document and archive
  - documents from M3/M5 builds, and a newer unknown section
  - clamping
  - the corrupt length
  - 3000-case archive fuzz
  - thread-count determinism and cancel
  - NaN/Inf real-time recovery
  - `AudioBuffer::sanitize`
- **Plug-in:** 6 test cases (11,758 assertions), all pass:
  - state round trip with A/B
  - M6-era state
  - garbage, truncated, future-version and bit-flipped state (300 cases)
  - NaN and huge values
  - latency at 44.1/48/88.2/96/192 kHz
  - bypass delay equal to the latency
  - blocks of 0, 1, 7, 33, 4096 and 8192 samples
  - NaN mid-stream
  - re-prepare at 96 kHz
  - CPU meter
- **Sanitizers:** the core suite passes under AddressSanitizer and
  UndefinedBehaviorSanitizer (Linux, local).
- **pluginval** strictness 10: pass. **ARA SDK test host:** rc 0, with only
  the known Models.cpp:70 assertions.
- **Remaining Debug-only noise:** deliberately damaged XML still triggers
  two JUCE parser assertions inside `parseXML`. The outcome is safe.
- **Not done:** loading by hand in real DAWs (no Windows desktop or DAW
  licences here). The checklist is ready.
