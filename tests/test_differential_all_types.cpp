// Differential test, gate 3 scope: every order type (limit, market, cancel, modify, IOC, FOK,
// iceberg, stop, stop-limit) plus call auctions.
#include "tests/diff_harness.hpp"
#include "tests/framework/test.hpp"

using namespace th;

TEST_CASE("differential: 1M events, every order type + auctions (gate 3)") {
    DiffStats s = runDiff(7, 1'000'000, 1000, StreamConfig{});
    printStats(s);
    CHECK_EQ(s.mismatches, 0);
    CHECK(s.kinds[(int)EvKind::Modified] > 10000 && s.cancelled > 10000);
    // Coverage: every order type and every interesting path actually happened.
    for (int t = 0; t < 4; ++t) CHECK(s.types[t] > 10000);
    CHECK(s.ioc > 10000 && s.fok > 10000 && s.icebergs > 10000);
    CHECK(s.cancels > 100000 && s.modifies > 100000);
    CHECK(s.kinds[(int)EvKind::Refill] > 1000);
    CHECK(s.kinds[(int)EvKind::Triggered] > 10000);
    CHECK(s.fokRejects > 1000);
    CHECK(s.kinds[(int)EvKind::Uncross] > 50 && s.uncrossTrades > 50);
    CHECK(s.auctionRejects > 100);
}

TEST_CASE("differential: 200k events with full invariant + book check after every event") {
    DiffStats s = runDiff(99, 200'000, 1, StreamConfig{});
    CHECK_EQ(s.mismatches, 0);
}

TEST_CASE("differential: 20 short seeds, tight price band (dense matching)") {
    StreamConfig cfg;
    cfg.spread = 3;
    cfg.maxQty = 20;
    for (uint64_t seed = 100; seed < 120; ++seed) {
        DiffStats s = runDiff(seed, 20'000, 1, cfg);
        CHECK_EQ(s.mismatches, 0);
        if (s.mismatches) break;
    }
}
