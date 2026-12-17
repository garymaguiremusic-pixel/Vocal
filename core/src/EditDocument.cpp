#include "vocalcore/EditDocument.h"
#include "vocalcore/BinaryIO.h"

namespace vc
{
namespace
{
    constexpr std::uint32_t kSectionLeveler = 1;
    constexpr std::uint32_t kSectionCleanup = 2;
    constexpr std::uint32_t kSectionGainOverrides = 3;
    constexpr std::uint32_t kSectionEventOverrides = 4;
    constexpr std::uint32_t kSectionSpectralEdits = 5;
    constexpr std::uint32_t kSectionRestore = 6;
    constexpr std::uint32_t kSectionEnd = 0xFFFFFFFF;

    // Each section is tag | u32 byte length | body, so readers can skip
    // sections they do not know (forward compatibility inside one version).
    template <typename Fn>
    void writeSection (BinaryWriter& w, std::uint32_t tag, Fn&& body)
    {
        BinaryWriter inner;
        body (inner);
        w.u32 (tag);
        w.u32 (static_cast<std::uint32_t> (inner.bytes.size()));
        w.raw (inner.bytes);
    }
}

std::vector<std::uint8_t> EditDocument::serialize() const
{
    BinaryWriter w;
    writeSection (w, kSectionLeveler, [this] (BinaryWriter& s)
    {
        s.f32 (leveler.targetLufs);
        s.f32 (leveler.rangeDb);
        s.f32 (leveler.speedPercent);
        s.f32 (leveler.preservePercent);
        s.boolean (leveler.enabled);
    });
    writeSection (w, kSectionCleanup, [this] (BinaryWriter& s)
    {
        s.f32 (cleanup.breathGainDb);
        s.f32 (cleanup.sibilanceGainDb);
        s.f32 (cleanup.plosivePercent);
        s.f32 (cleanup.clickInWordsPercent);
        s.f32 (cleanup.clickBetweenPercent);
        s.f32 (cleanup.outputGainDb);
    });
    writeSection (w, kSectionGainOverrides, [this] (BinaryWriter& s)
    {
        s.u32 (static_cast<std::uint32_t> (gainOverrides.size()));
        for (const auto& o : gainOverrides)
        {
            s.i64 (o.start);
            s.u32 (static_cast<std::uint32_t> (o.hopSamples));
            s.boolean (o.locked);
            s.u32 (static_cast<std::uint32_t> (o.gainDb.size()));
            for (float g : o.gainDb) s.f32 (g);
        }
    });
    writeSection (w, kSectionEventOverrides, [this] (BinaryWriter& s)
    {
        s.u32 (static_cast<std::uint32_t> (eventOverrides.size()));
        for (const auto& o : eventOverrides)
        {
            s.u8 (static_cast<std::uint8_t> (o.type));
            s.i64 (o.start);
            s.i64 (o.end);
            s.u8 (static_cast<std::uint8_t> (o.action));
            s.f32 (o.amountPercent);
        }
    });
    writeSection (w, kSectionSpectralEdits, [this] (BinaryWriter& s)
    {
        s.u32 (static_cast<std::uint32_t> (spectralEdits.size()));
        for (const auto& e : spectralEdits)
        {
            s.u8 (static_cast<std::uint8_t> (e.action));
            s.f32 (e.gainDb);
            s.u32 (e.fftSize);
            s.u32 (static_cast<std::uint32_t> (e.cells.size()));
            for (const auto& c : e.cells)
            {
                s.u32 (static_cast<std::uint32_t> (c.frame));
                s.u32 (c.bin0);
                s.u32 (c.bin1);
            }
        }
    });
    writeSection (w, kSectionRestore, [this] (BinaryWriter& s)
    {
        s.f32 (restore.dereverbPercent);
        s.f32 (restore.isolationPercent);
    });
    w.u32 (kSectionEnd);
    return std::move (w.bytes);
}

std::optional<EditDocument> EditDocument::deserialize (std::span<const std::uint8_t> bytes)
{
    EditDocument doc;
    BinaryReader r (bytes);

    for (;;)
    {
        const auto tag = r.u32();
        if (! r.ok()) return std::nullopt;
        if (tag == kSectionEnd) break;

        const auto len = r.u32();
        const auto rest = r.rawRemaining();
        if (! r.ok() || rest.size() < len) return std::nullopt;

        BinaryReader s (rest.first (len));
        switch (tag)
        {
            case kSectionLeveler:
                doc.leveler.targetLufs = s.f32();
                doc.leveler.rangeDb = s.f32();
                doc.leveler.speedPercent = s.f32();
                doc.leveler.preservePercent = s.f32();
                doc.leveler.enabled = s.boolean();
                break;
            case kSectionCleanup:
                doc.cleanup.breathGainDb = s.f32();
                doc.cleanup.sibilanceGainDb = s.f32();
                doc.cleanup.plosivePercent = s.f32();
                doc.cleanup.clickInWordsPercent = s.f32();
                doc.cleanup.clickBetweenPercent = s.f32();
                doc.cleanup.outputGainDb = s.f32();
                break;
            case kSectionGainOverrides:
            {
                const auto count = s.u32();
                for (std::uint32_t i = 0; i < count && s.ok(); ++i)
                {
                    CurveOverride o;
                    o.start = s.i64();
                    o.hopSamples = static_cast<int> (s.u32());
                    o.locked = s.boolean();
                    const auto numValues = s.u32();
                    if (! s.ok() || numValues > (1u << 26) || o.hopSamples <= 0) return std::nullopt;
                    o.gainDb.resize (numValues);
                    for (auto& g : o.gainDb) g = s.f32();
                    doc.gainOverrides.push_back (std::move (o));
                }
                break;
            }
            case kSectionEventOverrides:
            {
                const auto count = s.u32();
                for (std::uint32_t i = 0; i < count && s.ok(); ++i)
                {
                    EventOverride o;
                    const auto type = s.u8();
                    o.start = s.i64();
                    o.end = s.i64();
                    const auto action = s.u8();
                    o.amountPercent = s.f32();
                    if (! s.ok()) return std::nullopt;
                    if (type > static_cast<std::uint8_t> (EventType::Click)
                        || action > static_cast<std::uint8_t> (EventAction::Force))
                        continue;   // written by a newer version: drop rather than misread
                    o.type = static_cast<EventType> (type);
                    o.action = static_cast<EventAction> (action);
                    doc.eventOverrides.push_back (o);
                }
                break;
            }
            case kSectionSpectralEdits:
            {
                const auto count = s.u32();
                for (std::uint32_t i = 0; i < count && s.ok(); ++i)
                {
                    SpectralEdit e;
                    const auto action = s.u8();
                    e.gainDb = s.f32();
                    e.fftSize = s.u32();
                    const auto numCells = s.u32();
                    if (! s.ok() || numCells > (1u << 26)) return std::nullopt;
                    e.cells.resize (numCells);
                    for (auto& c : e.cells)
                    {
                        c.frame = static_cast<std::int32_t> (s.u32());
                        const auto b0 = s.u32(), b1 = s.u32();
                        if (b0 > 0xFFFF || b1 > 0xFFFF) return std::nullopt;
                        c.bin0 = static_cast<std::uint16_t> (b0);
                        c.bin1 = static_cast<std::uint16_t> (b1);
                    }
                    if (! s.ok()) return std::nullopt;
                    if (action > static_cast<std::uint8_t> (SpectralAction::Interpolate)) continue;   // newer action: drop
                    e.action = static_cast<SpectralAction> (action);
                    doc.spectralEdits.push_back (std::move (e));
                }
                break;
            }
            case kSectionRestore:
                doc.restore.dereverbPercent = s.f32();
                doc.restore.isolationPercent = s.f32();
                break;
            default:
                break; // unknown section: skip
        }
        if (! s.ok()) return std::nullopt;

        // advance the outer reader past the section body
        for (std::uint32_t i = 0; i < len; ++i) r.u8();
    }
    return doc;
}
} // namespace vc
