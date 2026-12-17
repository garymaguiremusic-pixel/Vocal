#pragma once

#include "EditDocument.h"

#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace vc
{
/** The ARA document archive: one EditDocument per audio modification,
    keyed by the host's persistent ID, inside a versioned StateContainer.

    Payload: u32 count | count x (str persistentID | u32 size | EditDocument bytes) */
struct Archive
{
    using Entry = std::pair<std::string, EditDocument>;

    static std::vector<std::uint8_t> encode (const std::vector<Entry>& entries);
    static std::optional<std::vector<Entry>> decode (std::span<const std::uint8_t> bytes);
};
} // namespace vc
