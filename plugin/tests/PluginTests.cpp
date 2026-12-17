// Plug-in level tests (M9): the real processor, without a host.
// State round trips and migration, damaged state, latency at every rate,
// host behaviour real-time code must survive, and the CPU meter.

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include "Parameters.h"
#include "PluginProcessor.h"

#include "vocalcore/StateContainer.h"

#include <cmath>
#include <random>

using vocal::VocalAudioProcessor;
namespace params = vocal::params;

namespace
{
float get (VocalAudioProcessor& p, const params::Spec& s)
{
    return p.parameters.getRawParameterValue (s.id)->load();
}

void set (VocalAudioProcessor& p, const char* id, float value)
{
    auto* param = p.parameters.getParameter (id);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}

juce::MemoryBlock saveState (VocalAudioProcessor& p)
{
    juce::MemoryBlock block;
    p.getStateInformation (block);
    return block;
}

/** Plug-in state as an earlier build wrote it: the APVTS XML in a v1
    container, with only the parameters that build had. */
juce::MemoryBlock legacyState (const juce::String& xml)
{
    const auto utf8 = xml.toStdString();
    const auto wrapped = vc::StateContainer::wrap ({ reinterpret_cast<const std::uint8_t*> (utf8.data()), utf8.size() });
    return { wrapped.data(), wrapped.size() };
}

void setDefaults (VocalAudioProcessor& p)
{
    for (const auto* s : params::all) set (p, s->id, s->def);
}

std::vector<float> phrases (double sr, double seconds)
{
    std::vector<float> x (std::size_t (seconds * sr), 0.0f);
    std::mt19937 rng (7);
    std::normal_distribution<float> noise (0.0f, 1.0f);
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        const double t = double (i) / sr;
        const bool voiced = std::fmod (t, 1.5) < 1.0;
        x[i] = 0.0005f * noise (rng) + (voiced ? 0.1f * float (std::sin (2.0 * 3.14159265358979 * 200.0 * t)) : 0.0f);
    }
    return x;
}
} // namespace

TEST_CASE ("Plug-in state round-trips every parameter, A/B and the editor size")
{
    VocalAudioProcessor a;
    set (a, params::target.id, -23.0f);
    set (a, params::breathGain.id, -25.0f);
    set (a, params::isolation.id, 35.0f);
    set (a, params::scOffset.id, 5.0f);
    a.switchAB (vc::ABCompare::Slot::B);   // B starts as a copy of A
    set (a, params::target.id, -14.0f);
    a.editorWidth = 1300;
    a.editorHeight = 777;
    const auto block = saveState (a);

    VocalAudioProcessor b;
    b.setStateInformation (block.getData(), (int) block.getSize());
    CHECK (get (b, params::target) == -14.0f);
    CHECK (get (b, params::breathGain) == -25.0f);
    CHECK (get (b, params::isolation) == 35.0f);
    CHECK (get (b, params::scOffset) == 5.0f);
    CHECK (b.activeABSlot() == vc::ABCompare::Slot::B);
    CHECK (b.editorWidth == 1300);
    CHECK (b.editorHeight == 777);

    b.switchAB (vc::ABCompare::Slot::A);   // A was saved with target -23
    CHECK (get (b, params::target) == -23.0f);
    CHECK (get (b, params::breathGain) == -25.0f);
}

TEST_CASE ("State from an M6 build (no sidechain offset, delta or A/B) loads; new controls take their defaults")
{
    VocalAudioProcessor p;
    set (p, params::scOffset.id, 7.0f);   // must be reset: the old state predates it
    const auto old = legacyState (R"(<?xml version="1.0" encoding="UTF-8"?>
<VocalParams editorWidth="1000" editorHeight="600">
  <PARAM id="target" value="-20.0"/>
  <PARAM id="range" value="6.0"/>
  <PARAM id="speed" value="70.0"/>
  <PARAM id="preserve" value="10.0"/>
  <PARAM id="breathGain" value="-30.0"/>
  <PARAM id="sibilanceGain" value="-8.0"/>
  <PARAM id="plosive" value="50.0"/>
  <PARAM id="clickWords" value="20.0"/>
  <PARAM id="clickGaps" value="90.0"/>
  <PARAM id="dereverb" value="25.0"/>
  <PARAM id="isolation" value="45.0"/>
  <PARAM id="output" value="-2.0"/>
</VocalParams>)");
    p.setStateInformation (old.getData(), (int) old.getSize());

    CHECK (get (p, params::target) == -20.0f);
    CHECK (get (p, params::range) == 6.0f);
    CHECK (get (p, params::speed) == 70.0f);
    CHECK (get (p, params::preserve) == 10.0f);
    CHECK (get (p, params::breathGain) == -30.0f);
    CHECK (get (p, params::sibilanceGain) == -8.0f);
    CHECK (get (p, params::plosiveAmount) == 50.0f);
    CHECK (get (p, params::clickInWords) == 20.0f);
    CHECK (get (p, params::clickBetween) == 90.0f);
    CHECK (get (p, params::dereverb) == 25.0f);
    CHECK (get (p, params::isolation) == 45.0f);
    CHECK (get (p, params::outputGain) == -2.0f);
    CHECK (get (p, params::scOffset) == params::scOffset.def);
    CHECK (p.parameters.getRawParameterValue (params::deltaListen)->load() == 0.0f);
    CHECK (p.activeABSlot() == vc::ABCompare::Slot::A);
    CHECK (p.editorWidth == 1000);
}

TEST_CASE ("Damaged, foreign and future plug-in state is ignored or made safe")
{
    VocalAudioProcessor p;
    set (p, params::target.id, -25.0f);

    SECTION ("garbage, empty and truncated data keep the current settings")
    {
        const char junk[] = "this is not a plug-in state";
        p.setStateInformation (junk, sizeof (junk));
        p.setStateInformation (nullptr, 0);
        auto good = saveState (p);
        p.setStateInformation (good.getData(), (int) good.getSize() / 2);
        CHECK (get (p, params::target) == -25.0f);

        std::mt19937 rng (99);
        for (int i = 0; i < 300; ++i)   // random damage to a real state
        {
            auto bytes = good;
            auto* d = static_cast<std::uint8_t*> (bytes.getData());
            for (int k = 0; k < 4; ++k) d[rng() % bytes.getSize()] ^= std::uint8_t (1u << (rng() % 8));
            p.setStateInformation (bytes.getData(), (int) bytes.getSize());
            for (const auto* s : params::all)
            {
                const float v = get (p, *s);
                REQUIRE (std::isfinite (v));
                REQUIRE (v >= s->min);
                REQUIRE (v <= s->max);
            }
        }
    }

    SECTION ("a newer format version is refused (we never guess at future formats)")
    {
        auto bytes = saveState (p);
        static_cast<std::uint8_t*> (bytes.getData())[4] = 99;   // format version (little-endian u32 after 'VOCL')
        set (p, params::target.id, -30.0f);
        p.setStateInformation (bytes.getData(), (int) bytes.getSize());
        CHECK (get (p, params::target) == -30.0f);
    }

    SECTION ("out-of-range, NaN and huge values are clamped")
    {
        const auto bad = legacyState (R"(<?xml version="1.0" encoding="UTF-8"?>
<VocalParams editorWidth="99999" editorHeight="-5">
  <PARAM id="target" value="1e30"/>
  <PARAM id="breathGain" value="nan"/>
  <PARAM id="output" value="-900"/>
  <AB active="B"><A target="nan" range="1e9"/><B target="-12"/></AB>
</VocalParams>)");
        p.setStateInformation (bad.getData(), (int) bad.getSize());
        CHECK (get (p, params::target) == params::target.max);
        CHECK (std::isfinite (get (p, params::breathGain)));
        CHECK (get (p, params::outputGain) == params::outputGain.min);
        CHECK (p.editorWidth == VocalAudioProcessor::maxEditorWidth);
        CHECK (p.editorHeight == VocalAudioProcessor::minEditorHeight);

        p.switchAB (vc::ABCompare::Slot::A);   // A's NaN target is dropped; range is clamped
        CHECK (std::isfinite (get (p, params::target)));
        CHECK (get (p, params::range) == params::range.max);
    }
}

TEST_CASE ("Latency is reported after prepare at every common rate and is the same in bypass")
{
    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
    {
        VocalAudioProcessor p;
        p.setPlayConfigDetails (2, 2, sr, 512);
        p.prepareToPlay (sr, 512);
        const int latency = p.getLatencySamples();
        INFO (sr << " Hz: " << latency << " samples");
        CHECK (latency > 0);
        CHECK (1000.0 * latency / sr < 45.0);   // documented: 39-42 ms

        // Bypass delays by exactly the latency, so the track stays in time.
        juce::AudioBuffer<float> buffer (p.getTotalNumInputChannels(), 512);
        juce::MidiBuffer midi;
        int impulseAt = -1;
        for (int block = 0; block < 2 + latency / 512 && impulseAt < 0; ++block)
        {
            buffer.clear();
            if (block == 0) for (int c = 0; c < 2; ++c) buffer.setSample (c, 0, 1.0f);
            p.processBlockBypassed (buffer, midi);
            for (int i = 0; i < 512; ++i)
                if (buffer.getSample (0, i) > 0.5f) impulseAt = block * 512 + i;
        }
        CHECK (impulseAt == latency);
    }
}

TEST_CASE ("Real-time processing survives what hosts actually do")
{
    VocalAudioProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 256);
    p.prepareToPlay (48000.0, 256);
    set (p, params::isolation.id, 40.0f);
    set (p, params::dereverb.id, 40.0f);
    const auto input = phrases (48000.0, 4.0);
    juce::MidiBuffer midi;

    auto run = [&] (const std::vector<int>& sizes, bool injectNaN)
    {
        bool finite = true;
        std::size_t pos = 0, k = 0;
        while (pos < input.size())
        {
            const int n = std::min<int> (sizes[k++ % sizes.size()], int (input.size() - pos));
            juce::AudioBuffer<float> buffer (p.getTotalNumInputChannels(), std::max (1, n));
            buffer.clear();
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i)
                    buffer.setSample (c, i, input[pos + std::size_t (i)]);
            if (injectNaN && pos < 48000 && pos + std::size_t (n) >= 48000)
                buffer.setSample (0, 0, std::numeric_limits<float>::quiet_NaN());
            p.processBlock (buffer, midi);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i)
                    finite = finite && std::isfinite (buffer.getSample (c, i));
            pos += std::size_t (n);
        }
        return finite;
    };

    // Blocks larger than prepared, single samples, odd sizes and empty blocks.
    CHECK (run ({ 256, 4096, 1, 0, 33, 1000, 8192, 7 }, false));
    // A NaN from upstream does not get stuck in the processing.
    CHECK (run ({ 256 }, true));
    const auto m = p.getRealtimeMeters();
    CHECK (std::isfinite (m.outputLufs));
    CHECK (m.outputLufs > -60.0f);   // still passing the voice after the NaN

    // Re-prepare at another rate and block size mid-session (sample-rate change).
    p.prepareToPlay (96000.0, 64);
    CHECK (p.getLatencySamples() == 3776);
    CHECK (run ({ 64, 128 }, false));
}

TEST_CASE ("CPU meter reports a plausible load")
{
    VocalAudioProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    const auto input = phrases (48000.0, 3.0);
    juce::AudioBuffer<float> buffer (p.getTotalNumInputChannels(), 512);
    juce::MidiBuffer midi;
    for (std::size_t pos = 0; pos + 512 <= input.size(); pos += 512)
    {
        buffer.clear();
        for (int c = 0; c < 2; ++c) buffer.copyFrom (c, 0, input.data() + pos, 512);
        p.processBlock (buffer, midi);
    }
    INFO ("load " << p.getCpuLoadPercent() << " %, peak " << p.getCpuPeakPercent() << " %");
    CHECK (p.getCpuLoadPercent() > 0.0f);
    CHECK (p.getCpuLoadPercent() < 100.0f);   // faster than real time even in Debug
    CHECK (p.getCpuPeakPercent() >= p.getCpuLoadPercent() * 0.5f);
}

int main (int argc, char* argv[])
{
    const juce::ScopedJuceInitialiser_GUI juce;   // the processor and APVTS expect a message manager
    return Catch::Session().run (argc, argv);
}
