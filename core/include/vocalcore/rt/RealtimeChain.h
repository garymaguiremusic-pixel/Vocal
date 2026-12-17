#pragma once

#include "vocalcore/EditDocument.h"
#include "vocalcore/restore/Restoration.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

/** Real-time mode (M7): the whole clean-up and leveling chain as a streaming
    insert, for hosts without ARA or for live use.

    Signal flow (one fixed latency, reported to the host):

      input ─► A: de-click ─► B: STFT: restore, de-ess, breath ─► C: plosive HPF ─► rider ─► output
                  (18 ms)       (one frame, gains per bin)                                gain
                     │
                     └─► detectors and rider level (a full STFT frame ahead of C)

    Sibilance and breath are decided per STFT frame and applied to that same
    frame, so their gains line up with the event and crossfade through the
    overlap-add. Plosives and the rider are measured on stage A's output, a
    full frame (~21 ms) ahead of stage C, so their gain changes start before
    the event.

    Real-time safe: everything is allocated in prepare(). process(),
    setSettings() and meters() never allocate, lock or block. */
namespace vc::rt
{
struct Settings
{
    LevelerSettings leveler;
    CleanupSettings cleanup;
    RestoreSettings restore;
    bool useSidechain = false;       // rider target follows the sidechain loudness
    float sidechainOffsetDb = 0.0f;  // vocal level relative to the sidechain
    bool delta = false;              // output only what the clean-up removes

    bool operator== (const Settings&) const = default;
};

/** What the editor shows (copied out of atomics, any thread). */
struct MeterValues
{
    float inputLufs = -120.0f;      // ~400 ms loudness of the input
    float outputLufs = -120.0f;
    float voiceLufs = -120.0f;      // rider's level estimate of the voice
    float sidechainLufs = -120.0f;
    float riderGainDb = 0.0f;
    float noiseFloorDb = -120.0f;
    float rt60 = 0.0f;              // 0 until the room has been estimated
    bool voice = false, breath = false, sibilance = false, plosive = false;
    std::uint32_t clicksRepaired = 0;
};

/** Online blind RT60 estimate from a frame-level track (same rules as the
    offline estimateRt60: free decays from peaks 25 dB above the floor,
    regression over the -5 to -30 dB part, median of recent decays). */
class Rt60Tracker
{
public:
    void prepare (double frameSeconds);
    void reset() noexcept;
    void push (float levelDb, float floorDb) noexcept;
    /** Seconds, or 0 if no decay has been measured yet. */
    float estimate() const noexcept { return current; }

private:
    void finishRun() noexcept;

    double dt = 0.005;
    std::size_t patience = 16;
    std::vector<float> run;          // levels from the peak on
    std::size_t runLen = 0, lastMin = 0;
    float runMin = 0.0f, prev1 = -200.0f, prev2 = -200.0f;
    bool tracking = false;
    static constexpr std::size_t kMaxCandidates = 15;
    std::array<float, kMaxCandidates> candidates {};
    std::size_t numCandidates = 0, nextCandidate = 0;
    float current = 0.0f;
};

class Chain
{
public:
    Chain();
    ~Chain();

    /** Allocates everything for this rate, block size and channel count. */
    void prepare (double sampleRate, int maxBlockSize, int maxChannels);
    void reset() noexcept;

    /** Fixed for a sample rate: de-click look-ahead plus one STFT frame. */
    int latencySamples() const noexcept;

    void setSettings (const Settings& settings) noexcept;

    /** Processes channels in place. sidechain may be null. numChannels must
        not exceed the prepared maximum; any block size works. */
    void process (float* const* channels, int numChannels, int numSamples,
                  const float* const* sidechain = nullptr, int numSidechainChannels = 0) noexcept;

    MeterValues meters() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace vc::rt
