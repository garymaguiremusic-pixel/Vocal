// State and archive compatibility (M9).
//
// tests/golden/ holds bytes written by this version of the format. They are
// never regenerated once committed: every later build must still load them
// to the same values. When the format changes, add a new golden file for the
// new version and keep the old ones, plus a migration step in Migration.cpp.
//
// To create a golden file for a NEW format version (never to "fix" an old
// one), run the tests once with VOCAL_WRITE_GOLDEN=1.

#include <catch2/catch_test_macros.hpp>

#include "vocalcore/Archive.h"
#include "vocalcore/BinaryIO.h"
#include "vocalcore/EditDocument.h"
#include "vocalcore/StateContainer.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>

using namespace vc;

namespace
{
std::filesystem::path goldenPath (const char* name) { return std::filesystem::path (VOCAL_GOLDEN_DIR) / name; }

std::vector<std::uint8_t> readFile (const std::filesystem::path& p)
{
    std::ifstream in (p, std::ios::binary);
    return { std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>() };
}

void writeFileIfAsked (const std::filesystem::path& p, const std::vector<std::uint8_t>& bytes)
{
    if (std::getenv ("VOCAL_WRITE_GOLDEN") == nullptr || std::filesystem::exists (p))
        return;   // never overwrite: golden files are frozen
    std::filesystem::create_directories (p.parent_path());
    std::ofstream out (p, std::ios::binary);
    out.write (reinterpret_cast<const char*> (bytes.data()), std::streamsize (bytes.size()));
}

/** A document with every section and every field away from its default:
    the format v1 reference. Do not change it (it must match the golden file). */
EditDocument fullDocumentV1()
{
    EditDocument d;
    d.leveler = { -21.0f, 9.0f, 70.0f, 15.0f, false };
    d.cleanup = { -18.0f, -7.0f, 55.0f, 25.0f, 90.0f, -3.0f };
    d.restore = { 35.0f, 60.0f };
    d.gainOverrides.push_back ({ 48000, 240, { 1.0f, 2.5f, -3.0f, 0.0f }, false });
    d.gainOverrides.push_back ({ 96000, 240, { -6.0f, -6.0f }, true });
    d.eventOverrides.push_back ({ EventType::Breath, 1000, 9000, EventAction::Bypass, 100.0f });
    d.eventOverrides.push_back ({ EventType::Click, 20000, 20100, EventAction::Force, 100.0f });
    d.eventOverrides.push_back ({ EventType::Sibilance, 30000, 36000, EventAction::Auto, 140.0f });
    SpectralEdit a;
    a.action = SpectralAction::Attenuate;
    a.gainDb = -30.0f;
    a.fftSize = 2048;
    a.cells = { { 10, 5, 40 }, { 11, 5, 42 } };
    SpectralEdit b;
    b.action = SpectralAction::Interpolate;
    b.fftSize = 4096;
    b.cells = { { 3, 100, 300 } };
    d.spectralEdits = { a, b };
    return d;
}

/** Re-encodes a document keeping only the listed section tags (how a
    document saved by an earlier build, before those sections existed, looks). */
std::vector<std::uint8_t> keepSections (const std::vector<std::uint8_t>& bytes, std::initializer_list<std::uint32_t> keep)
{
    BinaryReader r (bytes);
    BinaryWriter w;
    for (;;)
    {
        const auto tag = r.u32();
        if (tag == 0xFFFFFFFF || ! r.ok()) break;
        const auto len = r.u32();
        const auto body = r.rawRemaining().first (len);
        for (std::uint32_t i = 0; i < len; ++i) r.u8();
        if (std::find (keep.begin(), keep.end(), tag) == keep.end()) continue;
        w.u32 (tag);
        w.u32 (len);
        for (auto b : body) w.u8 (b);
    }
    w.u32 (0xFFFFFFFF);
    return w.bytes;
}

bool isSafe (const EditDocument& d)
{
    auto in = [] (float v, float lo, float hi) { return std::isfinite (v) && v >= lo && v <= hi; };
    bool ok = in (d.leveler.targetLufs, -40, 0) && in (d.leveler.rangeDb, 0, 24) && in (d.leveler.speedPercent, 0, 100)
           && in (d.leveler.preservePercent, 0, 100) && in (d.cleanup.breathGainDb, -40, 0)
           && in (d.cleanup.sibilanceGainDb, -24, 0) && in (d.cleanup.plosivePercent, 0, 100)
           && in (d.cleanup.clickInWordsPercent, 0, 100) && in (d.cleanup.clickBetweenPercent, 0, 100)
           && in (d.cleanup.outputGainDb, -24, 24) && in (d.restore.dereverbPercent, 0, 100)
           && in (d.restore.isolationPercent, 0, 100);
    for (const auto& o : d.gainOverrides)
    {
        ok = ok && o.hopSamples > 0 && o.start >= 0;
        for (float g : o.gainDb) ok = ok && in (g, -48, 48);
    }
    for (const auto& o : d.eventOverrides) ok = ok && in (o.amountPercent, 0, 200) && o.end >= o.start;
    for (const auto& e : d.spectralEdits)
    {
        ok = ok && in (e.gainDb, -120, 0) && e.fftSize >= 256 && e.fftSize <= 16384;
        for (const auto& c : e.cells) ok = ok && c.bin1 > c.bin0 && c.frame >= 0;
    }
    return ok;
}
} // namespace

TEST_CASE ("Golden v1: an edit document saved by format version 1 still loads")
{
    const auto path = goldenPath ("editdocument_v1.bin");
    writeFileIfAsked (path, fullDocumentV1().serialize());
    const auto bytes = readFile (path);
    REQUIRE_FALSE (bytes.empty());

    const auto doc = EditDocument::deserialize (bytes);
    REQUIRE (doc.has_value());
    CHECK (*doc == fullDocumentV1());
    // The current writer still produces the same bytes. If this fails on
    // purpose (a format change), bump kStateFormatVersion, add a migration
    // step and a new golden file; keep this one.
    CHECK (fullDocumentV1().serialize() == bytes);
}

TEST_CASE ("Golden v1: an ARA archive saved by format version 1 still loads")
{
    const auto path = goldenPath ("archive_v1.bin");
    writeFileIfAsked (path, Archive::encode ({ { "take-1", fullDocumentV1() }, { "take-2", EditDocument {} } }));
    const auto bytes = readFile (path);
    REQUIRE_FALSE (bytes.empty());

    const auto unwrapped = StateContainer::unwrap (bytes);
    REQUIRE (unwrapped.has_value());
    CHECK (unwrapped->savedVersion == 1);

    const auto entries = Archive::decode (bytes);
    REQUIRE (entries.has_value());
    REQUIRE (entries->size() == 2);
    CHECK ((*entries)[0].first == "take-1");
    CHECK ((*entries)[0].second == fullDocumentV1());
    CHECK ((*entries)[1].first == "take-2");
    CHECK ((*entries)[1].second == EditDocument {});
}

TEST_CASE ("Documents from earlier builds (fewer sections) load with defaults for the rest")
{
    const auto full = fullDocumentV1().serialize();

    // M3 wrote leveler + gain overrides only.
    auto m3 = EditDocument::deserialize (keepSections (full, { 1, 3 }));
    REQUIRE (m3.has_value());
    CHECK (m3->leveler == fullDocumentV1().leveler);
    CHECK (m3->gainOverrides == fullDocumentV1().gainOverrides);
    CHECK (m3->cleanup == CleanupSettings {});
    CHECK (m3->eventOverrides.empty());
    CHECK (m3->spectralEdits.empty());
    CHECK (m3->restore == RestoreSettings {});

    // M4/M5 had no restore section: de-reverb and isolation stay off.
    auto m5 = EditDocument::deserialize (keepSections (full, { 1, 2, 3, 4, 5 }));
    REQUIRE (m5.has_value());
    CHECK (m5->spectralEdits == fullDocumentV1().spectralEdits);
    CHECK (m5->restore == RestoreSettings {});

    // No sections at all (just the end marker): all defaults.
    auto none = EditDocument::deserialize (keepSections (full, {}));
    REQUIRE (none.has_value());
    CHECK (*none == EditDocument {});
}

TEST_CASE ("A section from a newer build is skipped, the rest loads")
{
    auto bytes = fullDocumentV1().serialize();
    bytes.resize (bytes.size() - 4);   // drop the end marker
    BinaryWriter w;
    w.u32 (77);                        // unknown tag
    w.u32 (5);
    for (int i = 0; i < 5; ++i) w.u8 (0xAB);
    w.u32 (0xFFFFFFFF);
    bytes.insert (bytes.end(), w.bytes.begin(), w.bytes.end());

    const auto doc = EditDocument::deserialize (bytes);
    REQUIRE (doc.has_value());
    CHECK (*doc == fullDocumentV1());
}

TEST_CASE ("Loaded values are clamped to what the controls allow; NaN falls back to the default")
{
    EditDocument bad = fullDocumentV1();
    bad.leveler.targetLufs = std::numeric_limits<float>::quiet_NaN();
    bad.leveler.rangeDb = 1e9f;
    bad.cleanup.breathGainDb = -std::numeric_limits<float>::infinity();
    bad.cleanup.outputGainDb = 500.0f;
    bad.restore.isolationPercent = -20.0f;
    bad.gainOverrides[0].gainDb[1] = std::numeric_limits<float>::quiet_NaN();
    bad.gainOverrides[0].gainDb[2] = 300.0f;
    bad.eventOverrides[2].amountPercent = 1e6f;
    bad.spectralEdits[0].gainDb = 40.0f;
    bad.spectralEdits[1].fftSize = 3000;   // not a power of two: dropped

    const auto doc = EditDocument::deserialize (bad.serialize());
    REQUIRE (doc.has_value());
    CHECK (isSafe (*doc));
    CHECK (doc->leveler.targetLufs == EditDocument {}.leveler.targetLufs);
    CHECK (doc->leveler.rangeDb == 24.0f);
    CHECK (doc->cleanup.breathGainDb == EditDocument {}.cleanup.breathGainDb);
    CHECK (doc->cleanup.outputGainDb == 24.0f);
    CHECK (doc->restore.isolationPercent == 0.0f);
    CHECK (doc->gainOverrides[0].gainDb[1] == 0.0f);
    CHECK (doc->gainOverrides[0].gainDb[2] == 48.0f);
    CHECK (doc->eventOverrides[2].amountPercent == 200.0f);
    CHECK (doc->spectralEdits.size() == 1);
    CHECK (doc->spectralEdits[0].gainDb == 0.0f);
}

TEST_CASE ("A corrupt length cannot make the loader allocate more than the data holds")
{
    // One gain override that claims 2^26 values (256 MB) in a few bytes.
    BinaryWriter body;
    body.u32 (1);          // count
    body.i64 (0);          // start
    body.u32 (240);        // hop
    body.boolean (false);  // locked
    body.u32 (1u << 26);   // values: far more than follow
    body.f32 (1.0f);
    BinaryWriter w;
    w.u32 (3);
    w.u32 (std::uint32_t (body.bytes.size()));
    w.bytes.insert (w.bytes.end(), body.bytes.begin(), body.bytes.end());
    w.u32 (0xFFFFFFFF);
    CHECK_FALSE (EditDocument::deserialize (w.bytes).has_value());
}

TEST_CASE ("Fuzz: damaged archives never crash and never load unsafe values")
{
    const auto golden = Archive::encode ({ { "take-1", fullDocumentV1() }, { "take-2", EditDocument {} } });
    std::mt19937 rng (1234);
    int loaded = 0;
    for (int iter = 0; iter < 3000; ++iter)
    {
        auto bytes = golden;
        const int kind = int (rng() % 4);
        if (kind == 0)        // flip a few bits
        {
            for (int k = 0; k < 1 + int (rng() % 4); ++k)
                bytes[rng() % bytes.size()] ^= std::uint8_t (1u << (rng() % 8));
        }
        else if (kind == 1)   // truncate
        {
            bytes.resize (rng() % bytes.size());
        }
        else if (kind == 2)   // overwrite 4 bytes with an extreme value (lengths, counts, floats)
        {
            const std::uint32_t values[] = { 0xFFFFFFFFu, 0x7FFFFFFFu, 0x7FC00000u /* NaN */, 0x7F800000u /* Inf */, 0u, 1u << 26 };
            const auto v = values[rng() % 6];
            const auto at = rng() % (bytes.size() - 4);
            std::memcpy (bytes.data() + at, &v, 4);
        }
        else                  // random bytes after a valid header
        {
            for (std::size_t i = 16; i < bytes.size(); ++i)
                if (rng() % 8 == 0) bytes[i] = std::uint8_t (rng());
        }

        if (const auto entries = Archive::decode (bytes))
        {
            ++loaded;
            for (const auto& [id, doc] : *entries)
                REQUIRE (isSafe (doc));
        }
    }
    CHECK (loaded > 0);   // some damage lands in values, not structure
}
