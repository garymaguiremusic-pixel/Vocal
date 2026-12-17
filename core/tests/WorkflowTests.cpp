#include <catch2/catch_test_macros.hpp>

#include "TestSignals.h"
#include "vocalcore/ABCompare.h"
#include "vocalcore/EditHistory.h"
#include "vocalcore/analysis/Analyzer.h"
#include "vocalcore/render/TakeRenderer.h"

#include <cmath>

using namespace vc;

namespace
{
EditDocument withBreath (float db)
{
    EditDocument d;
    d.cleanup.breathGainDb = db;
    return d;
}

EditStep step (const char* label, std::uint64_t take, const EditDocument& before, const EditDocument& after,
               std::uint64_t key = 0, double time = 0.0)
{
    EditStep s;
    s.label = label;
    s.changes.push_back ({ take, before, after });
    s.mergeKey = key;
    s.time = time;
    return s;
}
} // namespace

TEST_CASE ("Edit history: undo and redo restore exact documents")
{
    EditHistory h;
    const auto d0 = withBreath (-10), d1 = withBreath (-12), d2 = withBreath (-20);
    REQUIRE (h.record (step ("Breath -12", 1, d0, d1)));
    REQUIRE (h.record (step ("Breath -20", 1, d1, d2)));
    CHECK (h.undoLabel() == "Breath -20");
    CHECK_FALSE (h.canRedo());

    const auto* u = h.undo();
    REQUIRE (u != nullptr);
    CHECK (u->changes[0].before == d1);
    CHECK (h.redoLabel() == "Breath -20");
    CHECK (h.undo()->changes[0].before == d0);
    CHECK_FALSE (h.canUndo());
    CHECK (h.undo() == nullptr);

    CHECK (h.redo()->changes[0].after == d1);
    // A new edit after an undo drops the redo branch.
    REQUIRE (h.record (step ("Sibilance", 1, d1, withBreath (-5))));
    CHECK_FALSE (h.canRedo());
    CHECK (h.getSteps().size() == 2);
}

TEST_CASE ("Edit history: gestures merge, no-op steps are ignored")
{
    EditHistory h (200, 1.0);
    const auto d0 = withBreath (-10);
    CHECK_FALSE (h.record (step ("nothing", 1, d0, d0)));
    CHECK (h.getSteps().empty());

    // A knob drag: many steps with one key, close together, become one.
    auto prev = d0;
    for (int i = 1; i <= 10; ++i)
    {
        const auto next = withBreath (-10.0f - float (i));
        h.record (step ("Breath", 1, prev, next, 42, 0.05 * i));
        prev = next;
    }
    REQUIRE (h.getSteps().size() == 1);
    CHECK (h.getSteps()[0].changes[0].before == d0);
    CHECK (h.getSteps()[0].changes[0].after == withBreath (-20));

    // After a pause, or after closeGesture(), the same key starts a new step.
    h.record (step ("Breath", 1, prev, withBreath (-21), 42, 5.0));
    CHECK (h.getSteps().size() == 2);
    h.closeGesture();
    h.record (step ("Breath", 1, withBreath (-21), withBreath (-22), 42, 5.1));
    CHECK (h.getSteps().size() == 3);

    // A gesture that returns to its start leaves no step behind.
    h.record (step ("Breath", 1, withBreath (-22), withBreath (-21), 42, 5.2));
    CHECK (h.getSteps().size() == 2);
}

TEST_CASE ("Edit history: multi-take steps, jumps, forgetting takes, size limit")
{
    EditHistory h (3);
    EditStep both;
    both.label = "Knobs";
    both.changes.push_back ({ 1, withBreath (-10), withBreath (-15) });
    both.changes.push_back ({ 2, withBreath (-8), withBreath (-15) });
    h.record (both);
    h.record (step ("Take 2 only", 2, withBreath (-15), withBreath (-30)));
    h.record (step ("Take 1 only", 1, withBreath (-15), withBreath (-1)));

    const auto back = h.jumpTo (0);
    REQUIRE (back.size() == 4);
    CHECK (back[0] == std::pair<std::uint64_t, EditDocument> { 1, withBreath (-15) });
    CHECK (back[1] == std::pair<std::uint64_t, EditDocument> { 2, withBreath (-15) });
    CHECK (back[3].second == withBreath (-8));
    CHECK (h.getPosition() == 0);
    CHECK (h.jumpTo (2).size() == 3);
    CHECK (h.getPosition() == 2);

    h.forgetTake (2);
    REQUIRE (h.getSteps().size() == 2);   // "Take 2 only" is gone, "Knobs" keeps take 1
    CHECK (h.getPosition() == 1);
    CHECK (h.getSteps()[0].changes.size() == 1);

    for (int i = 0; i < 5; ++i) h.record (step ("x", 1, withBreath (float (-i)), withBreath (float (-i - 1))));
    CHECK (h.getSteps().size() == 3);
    CHECK (h.getPosition() == 3);
}

TEST_CASE ("A/B compare keeps two settings and tolerates new parameters")
{
    ABCompare ab;
    const ABCompare::Values a { { "target", -18.0f }, { "breath", -10.0f } };
    CHECK (ab.active() == ABCompare::Slot::A);
    CHECK_FALSE (ab.switchTo (ABCompare::Slot::A, a).has_value());

    // First switch: B starts as a copy of A.
    auto loaded = ab.switchTo (ABCompare::Slot::B, a);
    REQUIRE (loaded);
    CHECK (*loaded == a);

    ABCompare::Values b = a;
    b["breath"] = -30.0f;
    loaded = ab.switchTo (ABCompare::Slot::A, b);
    REQUIRE (loaded);
    CHECK (loaded->at ("breath") == -10.0f);
    loaded = ab.switchTo (ABCompare::Slot::B, *loaded);
    CHECK (loaded->at ("breath") == -30.0f);

    // A parameter added in a newer version keeps its current value.
    ABCompare::Values now = *loaded;
    now["newKnob"] = 7.0f;
    loaded = ab.switchTo (ABCompare::Slot::A, now);
    CHECK (loaded->at ("newKnob") == 7.0f);
    CHECK (loaded->at ("breath") == -10.0f);

    ab.copyActiveToOther (*loaded);
    CHECK (ab.stored (ABCompare::Slot::B) == ab.stored (ABCompare::Slot::A));
}

TEST_CASE ("Delta listen: silent when only levelling, carries what clean-up removes")
{
    testsig::ReferenceTake take;
    AudioBuffer original (1, take.audio.size(), take.sr);
    original.channels[0] = take.audio;
    const auto analysis = analysis::analyze (take.audio, take.sr);
    auto at = [&] (double s) { return std::int64_t (s * take.sr); };
    const auto n = int (take.audio.size());
    auto rms = [] (const std::vector<float>& x, std::int64_t a, std::int64_t b)
    {
        double s = 0;
        for (auto i = a; i < b; ++i) s += double (x[std::size_t (i)]) * x[std::size_t (i)];
        return 10.0 * std::log10 (s / double (b - a) + 1e-30);
    };

    EditDocument doc;
    doc.cleanup = { 0, 0, 0, 0, 0, 6.0f };   // clean-up off, +6 dB output; leveler on
    auto out = render::renderTake (original, analysis, doc);
    REQUIRE (out);
    std::vector<float> delta (static_cast<std::size_t> (n));
    render::renderDelta (original, out->audio, render::LinearGain::from (out->finalGain, doc.cleanup.outputGainDb), 0, 0, n, delta.data());
    CHECK (rms (delta, 0, n) < -100.0);   // leveler and output gain are not "removed"

    doc.cleanup = CleanupSettings {};
    doc.cleanup.breathGainDb = -40.0f;
    out = render::renderTake (original, analysis, doc);
    REQUIRE (out);
    render::renderDelta (original, out->audio, render::LinearGain::from (out->finalGain, doc.cleanup.outputGainDb), 0, 0, n, delta.data());
    CHECK (std::abs (rms (delta, at (0.4), at (0.6)) - rms (take.audio, at (0.4), at (0.6))) < 0.5);   // the breath
    CHECK (rms (delta, at (0.95), at (1.25)) < -100.0);                                                   // vowels untouched

    // Out-of-range samples are silent; a block in the middle matches the whole-take call.
    std::vector<float> part (100);
    render::renderDelta (original, out->audio, render::LinearGain::from (out->finalGain, 0.0f), 0, n - 50, 100, part.data());
    CHECK (part[99] == 0.0f);
}
