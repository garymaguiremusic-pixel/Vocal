#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace vc
{
/** Versioned envelope for anything we save: plug-in state and ARA archives.

    Layout: 'V','O','C','L' | u32 format version | u64 payload size | payload

    wrap() always writes kStateFormatVersion. unwrap() checks the header and
    runs the migration steps until the payload is current, so callers only
    ever parse the latest format. */
struct StateContainer
{
    static std::vector<std::uint8_t> wrap (std::span<const std::uint8_t> payload);

    struct Unwrapped
    {
        unsigned savedVersion = 0;               // version found in the data
        std::vector<std::uint8_t> payload;       // migrated to the current version
    };

    /** Returns nothing if the data is not ours, is truncated, or comes from a
        newer, unknown version (we never guess at future formats). */
    static std::optional<Unwrapped> unwrap (std::span<const std::uint8_t> data);

    /** A step converts a payload from version (index + 1) to (index + 2).
        Exposed for tests; production steps are registered in Migration.cpp. */
    using MigrationStep = std::function<std::optional<std::vector<std::uint8_t>> (std::span<const std::uint8_t>)>;
    static const std::vector<MigrationStep>& migrationSteps();
};
} // namespace vc
