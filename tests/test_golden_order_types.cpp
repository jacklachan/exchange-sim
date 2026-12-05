// Golden tests for gate 3: stop cascades, icebergs, modify priority rules, and the Fenwick
// numbers from spec 5.1 / 5.2 / 5.5. Book-level goldens run on both books.
#include "tests/framework/test.hpp"
#include "tests/helpers.hpp"
#include "tests/snapshot.hpp"

using namespace th;

namespace {

BookEvent triggered(uint64_t id, Side s, int32_t stopPx, uint32_t q) { return {EvKind::Triggered, s, Reason::None, id, 0, stopPx, q}; }
BookEvent refill(uint64_t id, Side s, int32_t px, uint32_t vis) { return {EvKind::Refill, s, Reason::None, id, 0, px, vis}; }

bool expectEvents(const std::vector<BookEvent>& got, const std::vector<BookEvent>& want) {
    if (got == want) return true;
    dump("got", got);
    dump("want", want);
    return false;
}

// Buy-stop cascade: each triggered stop lifts the next ask and triggers the next stop.
template <class Book>
void buyStopCascade() {
    Recorder rec;
    Book b(1024, &rec);
    b.submit(limit(1, Side::Sell, 101, 10));
    b.submit(limit(2, Side::Sell, 102, 10));
    b.submit(limit(3, Side::Sell, 103, 10));
    b.submit(limit(4, Side::Sell, 105, 50));
    b.submit(stop(5, Side::Buy, 101, 10));               // stop-market
    b.submit(stop(6, Side::Buy, 102, 10));
    b.submit(stopLimit(7, Side::Buy, 103, 104, 30));     // stop-limit: becomes buy 30 @ 104
    rec.take();
    b.submit(limit(8, Side::Buy, 101, 10));
    CHECK(expectEvents(rec.take(), {
        trade(8, 1, 101, 10, Side::Buy), done(1, Side::Sell, Reason::Filled, 101), done(8, Side::Buy, Reason::Filled, 101),
        triggered(5, Side::Buy, 101, 10), trade(5, 2, 102, 10, Side::Buy), done(2, Side::Sell, Reason::Filled, 102),
        done(5, Side::Buy, Reason::Filled, 0),
        triggered(6, Side::Buy, 102, 10), trade(6, 3, 103, 10, Side::Buy), done(3, Side::Sell, Reason::Filled, 103),
        done(6, Side::Buy, Reason::Filled, 0),
        triggered(7, Side::Buy, 103, 30), rested(7, Side::Buy, 104, 30),
    }));
    Snapshot s = snapshot(b);
    CHECK(s.stops.empty());
    CHECK(s.bids.size() == 1 && s.bids[0].id == 7 && s.asks.size() == 1 && s.asks[0].id == 4);
}

// Sell stops: two trigger in the same batch; the max-heap pops 99 first, but injection is in
// arrival (seq) order, so stop 4 (trigger 98, older) goes first.
template <class Book>
void sellStopBatchInSeqOrder() {
    Recorder rec;
    Book b(1024, &rec);
    b.submit(limit(1, Side::Buy, 99, 10));
    b.submit(limit(2, Side::Buy, 98, 10));
    b.submit(limit(3, Side::Buy, 97, 10));
    b.submit(stop(4, Side::Sell, 98, 5));
    b.submit(stop(5, Side::Sell, 99, 5));
    rec.take();
    b.submit(limit(6, Side::Sell, 98, 20));
    CHECK(expectEvents(rec.take(), {
        trade(1, 6, 99, 10, Side::Sell), done(1, Side::Buy, Reason::Filled, 99),
        trade(2, 6, 98, 10, Side::Sell), done(2, Side::Buy, Reason::Filled, 98), done(6, Side::Sell, Reason::Filled, 98),
        triggered(4, Side::Sell, 98, 5), trade(3, 4, 97, 5, Side::Sell), done(4, Side::Sell, Reason::Filled, 0),
        triggered(5, Side::Sell, 99, 5), trade(3, 5, 97, 5, Side::Sell), done(3, Side::Buy, Reason::Filled, 97),
        done(5, Side::Sell, Reason::Filled, 0),
    }));
    // A stop whose condition already holds (last = 97) triggers on arrival; with no bids left
    // the market remainder expires.
    b.submit(stop(7, Side::Sell, 100, 3));
    auto got = rec.take();
    CHECK(got.size() == 3 && got[1] == triggered(7, Side::Sell, 100, 3) && got[2] == done(7, Side::Sell, Reason::Expired, 0, 3));
    // Cancelling a pending stop removes it from its heap.
    b.submit(stop(8, Side::Buy, 200, 1));
    CHECK(b.cancel(8));
    CHECK(snapshot(b).stops.empty());
}

// Iceberg: only the slice is visible; a filled slice refills at the back of the queue.
template <class Book>
void icebergRefill() {
    Recorder rec;
    Book b(1024, &rec);
    b.submit(limit(1, Side::Sell, 100, 1000, Tif::Gtc, 100));  // iceberg 1000, slice 100
    b.submit(limit(2, Side::Sell, 100, 50));                    // plain order behind it
    rec.take();
    b.submit(limit(3, Side::Buy, 100, 100));
    CHECK(expectEvents(rec.take(), {trade(3, 1, 100, 100, Side::Buy), refill(1, Side::Sell, 100, 100),
                                    done(3, Side::Buy, Reason::Filled, 100)}));
    Snapshot s = snapshot(b);
    REQUIRE_EQ(s.asks.size(), 2u);
    CHECK(s.asks[0].id == 2 && s.asks[1].id == 1);  // iceberg lost time priority
    CHECK(s.asks[1].qty == 900 && s.asks[1].visible == 100);
    b.submit(limit(4, Side::Buy, 100, 120));
    CHECK(expectEvents(rec.take(), {trade(4, 2, 100, 50, Side::Buy), done(2, Side::Sell, Reason::Filled, 100),
                                    trade(4, 1, 100, 70, Side::Buy), done(4, Side::Buy, Reason::Filled, 100)}));
    // 830 left but only 30 visible: a FOK for 200 is rejected (FOK cannot see hidden size).
    b.submit(limit(5, Side::Buy, 100, 200, Tif::Fok));
    auto got = rec.take();
    CHECK(got.size() == 1 && got[0].reason == Reason::FokUnfillable);
    // An aggressor keeps eating refilled slices while the iceberg is still the best order.
    b.submit(limit(6, Side::Buy, 100, 300));
    CHECK(expectEvents(rec.take(), {
        trade(6, 1, 100, 30, Side::Buy), refill(1, Side::Sell, 100, 100),
        trade(6, 1, 100, 100, Side::Buy), refill(1, Side::Sell, 100, 100),
        trade(6, 1, 100, 100, Side::Buy), refill(1, Side::Sell, 100, 100),
        trade(6, 1, 100, 70, Side::Buy), done(6, Side::Buy, Reason::Filled, 100)}));
    s = snapshot(b);
    CHECK(s.asks.size() == 1 && s.asks[0].qty == 530 && s.asks[0].visible == 30);
}

// Modify: qty-down keeps priority; qty-up or price change loses it (and may match).
template <class Book>
void modifyPriority() {
    Recorder rec;
    Book b(1024, &rec);
    b.submit(limit(1, Side::Buy, 100, 10));
    b.submit(limit(2, Side::Buy, 100, 10));
    b.submit(limit(3, Side::Buy, 100, 10));
    b.submit(limit(9, Side::Sell, 102, 10));
    CHECK(b.modify(1, 100, 5));   // down: stays first
    CHECK(b.modify(2, 100, 20));  // up: goes behind 3
    Snapshot s = snapshot(b);
    REQUIRE_EQ(s.bids.size(), 3u);
    CHECK(s.bids[0].id == 1 && s.bids[0].qty == 5 && s.bids[1].id == 3 && s.bids[2].id == 2);
    rec.take();
    CHECK(b.modify(3, 102, 4));   // price change that crosses: trades as the aggressor
    CHECK(expectEvents(rec.take(), {{EvKind::Modified, Side::Buy, Reason::None, 3, 0, 102, 4},
                                    trade(3, 9, 102, 4, Side::Buy), done(3, Side::Buy, Reason::Filled, 102)}));
    CHECK(!b.modify(42, 100, 1));  // unknown
    b.submit(stop(10, Side::Buy, 500, 1));
    CHECK(!b.modify(10, 100, 1));  // stops are not modifiable
    auto got = rec.take();
    CHECK(got.back().reason == Reason::StopNotModifiable);
}

}  // namespace

TEST_CASE("golden stop cascade (buy stops, stop-limit rests) [reference]") { buyStopCascade<ref::ReferenceBook>(); }
TEST_CASE("golden stop cascade (buy stops, stop-limit rests) [engine]") { buyStopCascade<OrderBook>(); }
TEST_CASE("golden sell-stop batch injected in seq order [reference]") { sellStopBatchInSeqOrder<ref::ReferenceBook>(); }
TEST_CASE("golden sell-stop batch injected in seq order [engine]") { sellStopBatchInSeqOrder<OrderBook>(); }
TEST_CASE("golden iceberg refill to back of queue [reference]") { icebergRefill<ref::ReferenceBook>(); }
TEST_CASE("golden iceberg refill to back of queue [engine]") { icebergRefill<OrderBook>(); }
TEST_CASE("golden modify priority rules [reference]") { modifyPriority<ref::ReferenceBook>(); }
TEST_CASE("golden modify priority rules [engine]") { modifyPriority<OrderBook>(); }

TEST_CASE("golden Fenwick numbers: 5.1 deltas, 5.2 prefix + sweep descent, iceberg visibility [engine]") {
    Recorder rec;
    OrderBook b(1024, &rec);
    b.submit(limit(1, Side::Sell, 101, 100));
    b.submit(limit(2, Side::Sell, 101, 50));
    b.submit(limit(3, Side::Sell, 102, 200));
    const auto& ask = b.visibleDepth(Side::Sell);
    CHECK(ask.at(101) == 150 && ask.at(102) == 200);
    b.submit(limit(4, Side::Buy, 102, 180));
    CHECK_EQ(ask.at(101), 0);    // 150 - 150
    CHECK_EQ(ask.at(102), 170);  // 200 - 30
    CHECK_EQ(ask.prefix(102), 170);  // spec 5.2: FOK 250 @ 102 => 170 < 250 => reject
    CHECK_EQ(ask.lowerBound(100), 102);  // a market buy of 100 sweeps to tick 102
    CHECK_EQ(b.buySweepPrice(100), 102);
    CHECK_EQ(b.buySweepPrice(500), 102);  // too thin: worst case is the highest ask
    // Iceberg: Fenwick sees the slice only, total depth sees everything.
    b.submit(limit(5, Side::Sell, 103, 1000, Tif::Gtc, 100));
    CHECK_EQ(ask.at(103), 100);
    CHECK_EQ(b.totalDepth(Side::Sell).at(103), 1000);
    CHECK(b.checkInvariants() == nullptr);
}

TEST_CASE("golden 5.5 demand/supply table from Fenwick suffix/prefix sums [engine]") {
    OrderBook b(1024, nullptr);
    b.beginAuction();
    b.submit(limit(1, Side::Buy, 105, 100));
    b.submit(limit(2, Side::Buy, 104, 200));
    b.submit(limit(3, Side::Buy, 103, 150));
    b.submit(limit(4, Side::Sell, 102, 120));
    b.submit(limit(5, Side::Sell, 103, 180));
    b.submit(limit(6, Side::Sell, 104, 100));
    CHECK(b.checkInvariants() == nullptr);  // crossed is allowed during an auction
    struct Row { int32_t p; int64_t demand, supply; };
    for (Row r : {Row{102, 450, 120}, Row{103, 450, 300}, Row{104, 300, 400}, Row{105, 100, 400}}) {
        CHECK_EQ(b.totalDepth(Side::Buy).suffix(r.p), r.demand);
        CHECK_EQ(b.totalDepth(Side::Sell).prefix(r.p), r.supply);
    }
    AuctionResult a = b.indicativeUncross();
    CHECK(a.price == 104 && a.volume == 300 && a.imbalance == 100);
    b.uncross();
    CHECK(!b.inAuction() && b.bestBid() == 103 && b.bestAsk() == 104);
    CHECK(b.checkInvariants() == nullptr);
}
