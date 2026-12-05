// Golden tests: the worked examples of SPEC section 5 reproduced exactly, run against every
// book implementation (reference now; the engine book is added to the type list in gate 2).
#include "tests/framework/test.hpp"
#include "tests/helpers.hpp"
#include "tests/snapshot.hpp"

using namespace th;

namespace {

// Spec 5.1: asks A1=100@101 (oldest), A2=50@101, A3=200@102; buy 180 limit 102.
template <class Book>
void golden_5_1(Book& b, Recorder& rec) {
    b.submit(limit(1, Side::Sell, 101, 100));
    b.submit(limit(2, Side::Sell, 101, 50));
    b.submit(limit(3, Side::Sell, 102, 200));
    rec.take();
    b.submit(limit(4, Side::Buy, 102, 180));
    std::vector<BookEvent> want = {
        trade(4, 1, 101, 100, Side::Buy), done(1, Side::Sell, Reason::Filled, 101),
        trade(4, 2, 101, 50, Side::Buy),  done(2, Side::Sell, Reason::Filled, 101),
        trade(4, 3, 102, 30, Side::Buy),  done(4, Side::Buy, Reason::Filled, 102),
    };
    auto got = rec.take();
    CHECK(got == want);
    if (got != want) { dump("got", got); dump("want", want); }
    Snapshot s = snapshot(b);
    CHECK(s.bids.empty());          // buy fully filled, nothing rests
    REQUIRE_EQ(s.asks.size(), 1u);
    CHECK_EQ(s.asks[0].id, 3u);     // A3 stays with 170
    CHECK_EQ(s.asks[0].qty, 170u);
    CHECK_EQ(s.asks[0].price, 102);
}

template <class Book>
void run_5_1() {
    Recorder rec;
    Book b(1024, &rec);
    golden_5_1(b, rec);
}

// Spec 5.2: after 5.1, FOK buy 250 @ 102 sees only 170 => rejected without touching the book.
template <class Book>
void run_5_2() {
    Recorder rec;
    Book b(1024, &rec);
    golden_5_1(b, rec);
    Snapshot before = snapshot(b);
    b.submit(limit(5, Side::Buy, 102, 250, Tif::Fok));
    auto got = rec.take();
    REQUIRE_EQ(got.size(), 1u);
    CHECK(got[0] == (BookEvent{EvKind::Rejected, Side::Buy, Reason::FokUnfillable, 5, 0, 102, 250}));
    CHECK(snapshot(b) == before);
    // ...while a FOK for exactly 170 fills completely.
    b.submit(limit(6, Side::Buy, 102, 170, Tif::Fok));
    got = rec.take();
    CHECK(got.size() == 3 && got[0] == trade(6, 3, 102, 170, Side::Buy));
    CHECK(snapshot(b).asks.empty());
}

// Spec 5.5: call auction. 103 and 104 tie on volume 300; min imbalance picks 104.
template <class Book>
void run_5_5() {
    Recorder rec;
    Book b(1024, &rec);
    b.beginAuction();
    b.submit(limit(1, Side::Buy, 105, 100));
    b.submit(limit(2, Side::Buy, 104, 200));
    b.submit(limit(3, Side::Buy, 103, 150));
    b.submit(limit(4, Side::Sell, 102, 120));
    b.submit(limit(5, Side::Sell, 103, 180));
    b.submit(limit(6, Side::Sell, 104, 100));
    auto got = rec.take();
    CHECK_EQ(got.size(), 6u);  // all rest, no matching during the auction even though crossed
    for (auto& e : got) CHECK(e.kind == EvKind::Rested);
    b.uncross();
    got = rec.take();
    REQUIRE(!got.empty());
    CHECK(got[0] == (BookEvent{EvKind::Uncross, Side::None, Reason::None, 0, 0, 104, 300}));
    std::vector<BookEvent> want = {
        got[0],
        trade(1, 4, 104, 100, Side::None), done(1, Side::Buy, Reason::Filled, 105),
        trade(2, 4, 104, 20, Side::None),  done(4, Side::Sell, Reason::Filled, 102),
        trade(2, 5, 104, 180, Side::None), done(2, Side::Buy, Reason::Filled, 104), done(5, Side::Sell, Reason::Filled, 103),
    };
    CHECK(got == want);
    if (got != want) { dump("got", got); dump("want", want); }
    Snapshot s = snapshot(b);
    REQUIRE(s.bids.size() == 1 && s.asks.size() == 1);
    CHECK(s.bids[0].id == 3 && s.bids[0].qty == 150);  // 150 @ 103 left
    CHECK(s.asks[0].id == 6 && s.asks[0].qty == 100);  // 100 @ 104 left: book no longer crossed
}

}  // namespace

TEST_CASE("golden 5.1 continuous matching [reference]") { run_5_1<ref::ReferenceBook>(); }
TEST_CASE("golden 5.2 FOK reject [reference]") { run_5_2<ref::ReferenceBook>(); }
TEST_CASE("golden 5.5 auction clears at 104 [reference]") { run_5_5<ref::ReferenceBook>(); }
TEST_CASE("golden 5.1 continuous matching [engine]") { run_5_1<es::OrderBook>(); }
TEST_CASE("golden 5.2 FOK reject [engine]") { run_5_2<es::OrderBook>(); }
TEST_CASE("golden 5.5 auction clears at 104 [engine]") { run_5_5<es::OrderBook>(); }
