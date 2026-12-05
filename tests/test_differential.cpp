// Differential test, gate 2 scope: limit, market, cancel, modify.
#include "tests/diff_harness.hpp"
#include "tests/framework/test.hpp"

using namespace th;

TEST_CASE("differential: 1M events, limit/market/cancel/modify (gate 2)") {
    StreamConfig cfg;
    cfg.advancedTypes = false;
    cfg.auctions = false;
    DiffStats s = runDiff(2024, 1'000'000, 1000, cfg);
    printStats(s);
    CHECK_EQ(s.mismatches, 0);
    CHECK(s.kinds[(int)EvKind::Modified] > 10000 && s.cancelled > 10000);
    CHECK(s.kinds[(int)EvKind::Trade] > 100000);
    CHECK(s.types[(int)OrderType::Market] > 0 && s.cancels > 0 && s.modifies > 0);
}

TEST_CASE("differential: 200k events (gate 2 types), invariants + book compared after every event") {
    StreamConfig cfg;
    cfg.advancedTypes = false;
    cfg.auctions = false;
    DiffStats s = runDiff(77, 200'000, 1, cfg);
    CHECK_EQ(s.mismatches, 0);
}
