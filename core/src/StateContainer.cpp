#include "vocalcore/StateContainer.h"
#include "vocalcore/BinaryIO.h"
#include "vocalcore/Version.h"

#include <algorithm>

namespace vc
{
std::vector<std::uint8_t> StateContainer::wrap (std::span<const std::uint8_t> payload)
{
    BinaryWriter w;
    for (char c : kStateMagic) w.u8 (static_cast<std::uint8_t> (c));
    w.u32 (kStateFormatVersion);
    w.u64 (payload.size());
    w.raw (payload);
    return std::move (w.bytes);
}

std::optional<StateContainer::Unwrapped> StateContainer::unwrap (std::span<const std::uint8_t> data)
{
    BinaryReader r (data);
    for (char c : kStateMagic)
        if (r.u8() != static_cast<std::uint8_t> (c))
            return std::nullopt;

    const auto version = r.u32();
    const auto size = r.u64();
    if (! r.ok() || version == 0 || version > kStateFormatVersion)
        return std::nullopt;

    const auto rest = r.rawRemaining();
    if (rest.size() < size)
        return std::nullopt;

    Unwrapped out;
    out.savedVersion = version;
    out.payload.assign (rest.begin(), rest.begin() + static_cast<std::ptrdiff_t> (size));

    const auto& steps = migrationSteps();
    for (unsigned v = version; v < kStateFormatVersion; ++v)
    {
        if (v - 1 >= steps.size())
            return std::nullopt;
        auto next = steps[v - 1] (out.payload);
        if (! next)
            return std::nullopt;
        out.payload = std::move (*next);
    }
    return out;
}
} // namespace vc
