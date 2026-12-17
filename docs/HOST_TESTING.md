# Host testing

What is checked automatically on every push, and what still needs a person
with each DAW. Windows 10/11 x64 only for now.

## Automated (Windows CI, every push)

| Check | What it covers |
|---|---|
| Unit tests (`vocalcore_tests`) | DSP, analysis, rendering, real-time chain (no allocation, block-size invariance, NaN recovery), edit history, A/B, golden v1 state files, fuzzed archives |
| Plug-in tests (`VocalPluginTests`) | The real processor without a host: state round trip, state from an M6 build, damaged/foreign/future state, latency at 44.1–192 kHz, bypass delay, odd/oversized/empty blocks, NaN input, re-prepare at a new rate, CPU meter |
| pluginval, strictness 10 | VST3 loading, parameters, state, threading, processing at several rates and block sizes, fuzzed parameter changes |
| ARA SDK test host (Debug, ARA API validation on) | Document lifecycle, edit cycles, archiving and restoring, playback rendering, content changes |
| Benchmark (`vocal_bench`) | Analysis/render time per minute, real-time CPU at 3 rates × 3 block sizes, reported latency (uploaded as an artifact) |
| Editor screenshots | Both modes at 1200×720 and 800×500, delta badge (uploaded as an artifact) |

## Manual (needs each host; not done yet)

Nobody has yet loaded the plug-in by hand in a real DAW. Run this list in
each host below before a release, with the CI build artifact
`Vocal-VST3-Windows-x64` copied to `C:\Program Files\Common Files\VST3`.

| Host | ARA | Notes |
|---|---|---|
| Studio One 6/7 | yes | ARA reference host |
| Cubase / Nuendo 13+ | yes | Extension slot on audio events |
| REAPER 7 | yes | Item FX, ARA enabled in preferences |
| Cakewalk / Sonar | yes | Region FX |
| Bitwig, Ableton Live, FL Studio | no | Real-time mode only |

**ARA mode**
1. Add Vocal as an ARA extension on a vocal clip. The take editor opens and
   "Analysing take..." changes to the event summary.
2. Move every knob; playback follows within a second. Undo/Redo and the
   History menu step through the edits; Ctrl+Z works when the window has focus.
3. Bypass a breath, draw gain, add a spectral selection. Save, close and
   reopen the project: all edits come back (ARA archive).
4. Split the clip, duplicate it, change its content (offline process in the
   host): each part shows its own edits; changed audio is re-analysed.
5. Delta on: only removed material plays; the header shows the badge.
6. A/B: switch, copy, save, reopen: both sets come back.
7. Render/bounce the track: the result matches playback.
8. Two instances on two clips at once; close the editor during analysis.
9. Hover the status line: load/analysis and render times are shown.

**Real-time mode**
1. Insert on a vocal track. The host shows 39–42 ms latency and compensates
   it (check a click track lines up).
2. Bypass in the host: still in time (bypass keeps the delay).
3. Sidechain: route a music bus to the sidechain input, press Sidechain; the
   rider follows the music.
4. Change the project sample rate (44.1 → 96 kHz) during playback.
5. Watch the CPU readout; compare with the host's own meter.
6. Automate Target and Output; save and reopen.

**Both:** resize the window from 800×500 to full screen; the size is saved.
Every knob moves 1 step per mouse-wheel notch.

Record results (host, version, pass/fail, notes) in `docs/STATUS.md`.
