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
