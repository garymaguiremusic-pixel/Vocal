#include <catch2/catch_test_macros.hpp>

#include "vocalcore/Archive.h"

using namespace vc;

TEST_CASE ("Archive round-trips several modifications")
{
    EditDocument a, b;
    a.leveler.targetLufs = -16.0f;
    b.cleanup.plosivePercent = 12.0f;

    const auto bytes = Archive::encode ({ { "mod-A", a }, { "mod-B", b } });
    const auto decoded = Archive::decode (bytes);

    REQUIRE (decoded.has_value());
    REQUIRE (decoded->size() == 2);
    CHECK ((*decoded)[0].first == "mod-A");
    CHECK ((*decoded)[0].second == a);
    CHECK ((*decoded)[1].first == "mod-B");
    CHECK ((*decoded)[1].second == b);
}

TEST_CASE ("Archive handles empty documents and rejects corruption")
{
    const auto empty = Archive::decode (Archive::encode ({}));
    REQUIRE (empty.has_value());
    CHECK (empty->empty());

    auto bytes = Archive::encode ({ { "x", EditDocument {} } });
    bytes.resize (bytes.size() - 3);
    CHECK_FALSE (Archive::decode (bytes).has_value());
}
