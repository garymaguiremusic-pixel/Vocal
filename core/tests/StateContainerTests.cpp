#include <catch2/catch_test_macros.hpp>

#include "vocalcore/BinaryIO.h"
#include "vocalcore/StateContainer.h"
#include "vocalcore/Version.h"

using namespace vc;

TEST_CASE ("StateContainer round-trips a payload at the current version")
{
    BinaryWriter w;
    w.str ("hello");
    w.f64 (-23.5);
    const auto wrapped = StateContainer::wrap (w.bytes);

    const auto un = StateContainer::unwrap (wrapped);
    REQUIRE (un.has_value());
    CHECK (un->savedVersion == kStateFormatVersion);

    BinaryReader r (un->payload);
    CHECK (r.str() == "hello");
    CHECK (r.f64() == -23.5);
    CHECK (r.ok());
}

TEST_CASE ("StateContainer rejects foreign, truncated and future data")
{
    const std::vector<std::uint8_t> foreign { 'X', 'M', 'L', '!', 1, 0, 0, 0 };
    CHECK_FALSE (StateContainer::unwrap (foreign).has_value());

    auto wrapped = StateContainer::wrap (std::vector<std::uint8_t> (16, 7));
    auto truncated = wrapped;
    truncated.resize (truncated.size() - 1);
    CHECK_FALSE (StateContainer::unwrap (truncated).has_value());

    auto future = wrapped;
    future[4] = static_cast<std::uint8_t> (kStateFormatVersion + 1);
    CHECK_FALSE (StateContainer::unwrap (future).has_value());
}

TEST_CASE ("BinaryReader fails safely on over-reads")
{
    const std::vector<std::uint8_t> two { 1, 2 };
    BinaryReader r (two);
    CHECK (r.u32() == 0);
    CHECK_FALSE (r.ok());
    CHECK (r.str().empty());
}
