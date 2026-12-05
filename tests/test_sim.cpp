// Determinism of the seeded generator, the order stream and the event-log hash.
#include "engine/market/event_log.hpp"
#include "engine/sim/order_stream.hpp"
#include "engine/sim/rng.hpp"
#include "tests/framework/test.hpp"

using namespace es;

TEST_CASE("rng: same seed same stream, different seed different stream") {
    Rng a(42), b(42), c(43);
    bool anyDiff = false;
    for (int i = 0; i < 100000; ++i) {
        uint64_t x = a.next();
        CHECK_EQ(x, b.next());
        anyDiff |= x != c.next();
    }
    CHECK(anyDiff);
    // Known first value pins the algorithm (xoshiro256** seeded via splitmix64) across platforms.
    Rng d(1);
    CHECK_EQ(d.next(), 0xb3f2af6d0fc710c5ull);
    // below() stays in range and hits both ends.
    Rng r(7);
    bool lo = false, hi = false;
    for (int i = 0; i < 100000; ++i) { auto v = r.range(-3, 3); CHECK(v >= -3 && v <= 3); lo |= v == -3; hi |= v == 3; }
    CHECK(lo && hi);
}

TEST_CASE("order stream: deterministic for a seed") {
    OrderStream s1(99, {}), s2(99, {});
    for (int i = 0; i < 100000; ++i) {
        BookCommand a = s1.next(), b = s2.next();
        CHECK(a.kind == b.kind && a.id == b.id && a.price == b.price && a.qty == b.qty && a.spec.id == b.spec.id &&
              a.spec.price == b.spec.price && a.spec.qty == b.spec.qty && a.spec.type == b.spec.type);
    }
}

TEST_CASE("event log: fixed 56-byte records, FNV-1a running hash") {
    CHECK_EQ(fnv1a("", 0), kFnvOffset);
    CHECK_EQ(fnv1a("a", 1), 0xaf63dc4c8601ec8cull);  // published FNV-1a 64 test vector
    EventLog l1, l2;
    LogEvent e{};
    e.kind = (uint8_t)EvKind::Trade; e.price = 101; e.qty = 100;
    l1.append(e); l2.append(e);
    CHECK_EQ(l1.hash(), l2.hash());
    CHECK(l1.sameBytes(l2));
    e.qty = 101;
    l2.append(e); l1.append(e);
    CHECK_EQ(l1.events()[1].seq, 1u);
    CHECK_EQ(l1.hash(), fnv1a(l1.events().data(), 2 * sizeof(LogEvent)));
}
