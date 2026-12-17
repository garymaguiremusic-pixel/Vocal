// vocal_bench: times every stage of the offline (ARA) pipeline and the
// real-time chain on one minute of the synthetic reference take, and prints
// the reported latency. JUCE-free, so it runs anywhere the core builds.
//
//   vocal_bench [seconds=60]
//
// CI runs it on the Windows runner and keeps the output (docs/STATUS.md, M9).

#include "../core/tests/TestSignals.h"

#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/render/TakeRenderer.h"
#include "vocalcore/rt/RealtimeChain.h"
#include "vocalcore/spectral/Spectral.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace
{
using Clock = std::chrono::steady_clock;

template <typename Fn>
double timeMs (Fn&& fn)
{
    const auto t0 = Clock::now();
    fn();
    return std::chrono::duration<double, std::milli> (Clock::now() - t0).count();
}

vc::AudioBuffer makeTake (double sr, double seconds)
{
    testsig::ReferenceTake take (sr);
    vc::AudioBuffer audio (2, 0, sr);
    while (audio.channels[0].size() < std::size_t (seconds * sr))
        for (auto& ch : audio.channels)
            ch.insert (ch.end(), take.audio.begin(), take.audio.end());
    for (auto& ch : audio.channels)
        ch.resize (std::size_t (seconds * sr));
    return audio;
}

void offline (double sr, double seconds)
{
    const auto audio = makeTake (sr, seconds);
    const auto mono = audio.mixToMono();
    const double perMin = 60.0 / seconds;

    vc::AnalysisResult r;
    r.sampleRate = sr;
    r.numSamples = std::int64_t (mono.size());
    std::printf ("\nOffline (ARA) pipeline, %.0f Hz stereo, per minute of audio:\n", sr);
    const double frames = timeMs ([&] { r.frames = vc::analysis::computeFrames (mono, sr); });
    const double loud   = timeMs ([&] { vc::analysis::computeLoudness (mono, sr, r); vc::analysis::computeActivity (r); });
    const double events = timeMs ([&] { vc::analysis::detectSibilance (r); vc::analysis::detectPlosives (mono, r);
                                        vc::analysis::detectBreaths (r); vc::analysis::computeSegments (r); });
    const double clicks = timeMs ([&] { vc::analysis::detectClicks (mono, r); });
    const double region = timeMs ([&] { vc::analysis::measureRegionLoudness (r); });
    const double hash   = timeMs ([&] { (void) vc::analysis::hashContent (mono, sr); });
    vc::AnalysisResult full;
    const double whole  = timeMs ([&] { full = vc::analysis::analyze (mono, sr); });
    std::printf ("  analysis total        %7.0f ms\n", whole * perMin);
    std::printf ("    frame features      %7.0f ms\n", frames * perMin);
    std::printf ("    loudness/activity   %7.0f ms\n", loud * perMin);
    std::printf ("    sib/plosive/breath  %7.0f ms\n", events * perMin);
    std::printf ("    clicks              %7.0f ms\n", clicks * perMin);
    std::printf ("    region loudness     %7.0f ms\n", region * perMin);
    std::printf ("    content hash        %7.0f ms\n", hash * perMin);

    vc::EditDocument edits;
    const double render = timeMs ([&] { (void) vc::render::renderTake (audio, full, edits); });
    edits.restore = { 60.0f, 60.0f };
    const double renderRestore = timeMs ([&] { (void) vc::render::renderTake (audio, full, edits); });
    const double spec = timeMs ([&] { (void) vc::spectral::computeSpectrogram (audio, 256, 40.0); });
    std::printf ("  render (defaults)     %7.0f ms\n", render * perMin);
    std::printf ("  render (restore 60/60)%7.0f ms\n", renderRestore * perMin);
    std::printf ("  spectrogram (display) %7.0f ms\n", spec * perMin);
}

void realtime (double sr, double seconds)
{
    auto audio = makeTake (sr, seconds);
    std::printf ("\nReal-time chain, %.0f Hz stereo:\n", sr);
    for (int block : { 64, 256, 1024 })
    {
        for (int mode = 0; mode < 2; ++mode)
        {
            auto work = audio;
            vc::rt::Chain chain;
            chain.prepare (sr, block, 2);
            vc::rt::Settings s;
            if (mode == 1) { s.restore = { 60.0f, 60.0f }; s.useSidechain = true; }
            chain.setSettings (s);
            const double ms = timeMs ([&]
            {
                float* p[2];
                for (std::size_t pos = 0; pos + std::size_t (block) <= work.numSamples(); pos += std::size_t (block))
                {
                    p[0] = work.channels[0].data() + pos;
                    p[1] = work.channels[1].data() + pos;
                    chain.process (p, 2, block, p, 2);
                }
            });
            std::printf ("  block %4d, %-26s %5.2f %% of one core   latency %d samples (%.1f ms)\n", block,
                         mode ? "restore 60/60 + sidechain:" : "defaults:", 100.0 * ms / (1000.0 * seconds),
                         chain.latencySamples(), 1000.0 * chain.latencySamples() / sr);
        }
    }
}
} // namespace

int main (int argc, char* argv[])
{
    const double seconds = argc > 1 ? std::atof (argv[1]) : 60.0;
    std::printf ("vocal_bench: %.0f s of the reference take, %u hardware threads\n", seconds,
                 std::thread::hardware_concurrency());
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        offline (sr, seconds);
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        realtime (sr, seconds);
    return 0;
}
