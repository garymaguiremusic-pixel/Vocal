#include <catch2/catch_test_macros.hpp>

#include "vocalcore/SnapshotSlot.h"

#include <array>
#include <thread>

using namespace vc;

namespace
{
struct Payload
{
    explicit Payload (int v) { values.fill (v); }
    std::array<int, 64> values;
};
}

TEST_CASE ("SnapshotSlot: readers always see a complete snapshot under concurrent publishing")
{
    SnapshotSlot<Payload> slot;
    slot.publish (std::make_unique<Payload> (0));

    std::atomic<bool> stop { false };
    std::atomic<int> torn { 0 };
    std::atomic<long> reads { 0 };

    std::thread reader ([&]
    {
        while (! stop.load())
        {
            SnapshotSlot<Payload>::Reader r (slot);
            if (! r) { torn.fetch_add (1); continue; }
            const int first = r->values[0];
            for (int v : r->values)
                if (v != first) torn.fetch_add (1);
            reads.fetch_add (1);
        }
    });

    // Let the reader get going first, or a fast publisher can finish before
    // the thread has started (seen as reads == 0 on a loaded machine).
    while (reads.load() == 0) std::this_thread::yield();

    for (int i = 1; i <= 5000; ++i)
    {
        slot.publish (std::make_unique<Payload> (i));
        if (i % 16 == 0) slot.collectGarbage();
    }
    stop = true;
    reader.join();

    slot.collectGarbage();
    CHECK (torn.load() == 0);
    CHECK (reads.load() > 0);
    SnapshotSlot<Payload>::Reader last (slot);
    CHECK (last->values[0] == 5000);
}

TEST_CASE ("SnapshotSlot: empty slot reads as null")
{
    SnapshotSlot<Payload> slot;
    SnapshotSlot<Payload>::Reader r (slot);
    CHECK_FALSE (r);
}
