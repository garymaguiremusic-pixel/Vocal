#include <catch2/catch_test_macros.hpp>

#include "vocalcore/EditDocument.h"

using namespace vc;

TEST_CASE ("EditDocument round-trips through serialize/deserialize")
{
    EditDocument doc;
    doc.leveler.targetLufs = -21.0f;
    doc.leveler.enabled = false;
    doc.cleanup.breathGainDb = -30.0f;

    const auto restored = EditDocument::deserialize (doc.serialize());
    REQUIRE (restored.has_value());
    CHECK (*restored == doc);
}

TEST_CASE ("EditDocument rejects truncated data")
{
    auto bytes = EditDocument {}.serialize();
    bytes.resize (bytes.size() / 2);
    CHECK_FALSE (EditDocument::deserialize (bytes).has_value());
}
