#include "vocalcore/Archive.h"
#include "vocalcore/BinaryIO.h"
#include "vocalcore/StateContainer.h"

namespace vc
{
std::vector<std::uint8_t> Archive::encode (const std::vector<Entry>& entries)
{
    BinaryWriter w;
    w.u32 (static_cast<std::uint32_t> (entries.size()));
    for (const auto& [id, doc] : entries)
    {
        w.str (id);
        const auto bytes = doc.serialize();
        w.u32 (static_cast<std::uint32_t> (bytes.size()));
        w.raw (bytes);
    }
    return StateContainer::wrap (w.bytes);
}

std::optional<std::vector<Archive::Entry>> Archive::decode (std::span<const std::uint8_t> bytes)
{
    const auto unwrapped = StateContainer::unwrap (bytes);
    if (! unwrapped)
        return std::nullopt;

    BinaryReader r (unwrapped->payload);
    const auto count = r.u32();
    std::vector<Entry> out;

    for (std::uint32_t i = 0; i < count; ++i)
    {
        auto id = r.str();
        const auto size = r.u32();
        const auto rest = r.rawRemaining();
        if (! r.ok() || rest.size() < size)
            return std::nullopt;

        auto doc = EditDocument::deserialize (rest.first (size));
        if (! doc)
            return std::nullopt;
        out.emplace_back (std::move (id), std::move (*doc));

        for (std::uint32_t k = 0; k < size; ++k)
            r.u8();
    }

    if (! r.ok())
        return std::nullopt;
    return out;
}
} // namespace vc
