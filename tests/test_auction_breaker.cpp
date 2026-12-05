// Gate 5: call auctions and circuit breakers at the exchange level, plus the monotonic deque
// oracle. Prices around 10,000 ticks so 1 tick = 0.01% and the 5% boundary is exact.
#include <algorithm>
#include <deque>

#include "engine/ds/monotonic_deque.hpp"
#include "engine/market/circuit_breaker.hpp"
#include "engine/market/exchange.hpp"
#include "engine/sim/rng.hpp"
#include "tests/framework/test.hpp"

using namespace es;

TEST_CASE("oracle: monotonic deque window min/max vs brute force (1M ops)") {
    MonotonicDeque<false> lo;
    MonotonicDeque<true> hi;
    std::deque<std::pair<uint64_t, int32_t>> window;  // oracle: every entry still in the window
    Rng rng(9);
    uint64_t t = 0;
    const uint64_t W = 100;
    int bad = 0;
    for (int op = 0; op < 1'000'000; ++op) {
        t += rng.below(4);
        int32_t p = (int32_t)rng.range(1, 1000);
        lo.push(t, p);
        hi.push(t, p);
        window.push_back({t, p});
        uint64_t cutoff = t >= W ? t - W : 0;
        lo.expire(cutoff);
        hi.expire(cutoff);
        while (window.front().first < cutoff) window.pop_front();
        int32_t mn = INT32_MAX, mx = INT32_MIN;
        for (auto& [wt, wp] : window) { mn = std::min(mn, wp); mx = std::max(mx, wp); }
        if (lo.best() != mn || hi.best() != mx) ++bad;
        if (lo.size() > window.size() || hi.size() > window.size()) ++bad;
    }
    CHECK_EQ(bad, 0);
}

TEST_CASE("circuit breaker unit: 4.99% / 5.00% do not trip, 5.01% trips; window edge inclusive") {
    const uint64_t W = 300 * kNsPerSec;
    {
        CircuitBreaker b(W, 500);
        CHECK(!b.onTrade(0, 10000));
        CHECK(!b.onTrade(1, 10499));  // 4.99%
        CHECK(!b.onTrade(2, 10500));  // exactly 5.00%: not "> 5%"
        CHECK(b.onTrade(3, 10501));   // 5.01%
    }
    {
        CircuitBreaker b(W, 500);     // downward move: percentage of the window minimum
        CHECK(!b.onTrade(0, 10000));
        CHECK(!b.onTrade(1, 9524));   // 476 / 9524 = 4.998%
        CHECK(b.onTrade(2, 9523));    // 477 / 9523 = 5.009%
    }
    {
        CircuitBreaker b(W, 500);
        CHECK(!b.onTrade(0, 10000));
        CHECK(b.onTrade(W, 10600));   // exactly 5 minutes old: still in the window
    }
    {
        CircuitBreaker b(W, 500);
        CHECK(!b.onTrade(0, 10000));
        CHECK(!b.onTrade(W + 1, 10600));  // 1 ns older than the window: expired
        CHECK(b.windowMin() == 10600 && b.windowMax() == 10600);
    }
}

namespace {

struct Market {
    Exchange ex;
    uint32_t mm, taker;
    explicit Market(ExchangeConfig cfg) : ex(cfg) {
        mm = ex.openAccount(4'000'000'000ll, 1'000'000);
        taker = ex.openAccount(4'000'000'000ll, 1'000'000);
    }
    static ExchangeConfig cfg(bool startInAuction = false) {
        ExchangeConfig c;
        c.symbols = 1;
        c.maxTicks = 20000;
        c.startInAuction = startInAuction;
        c.invariantEvery = 1;
        return c;
    }
    SubmitResult limit(uint32_t acct, Side s, int32_t px, uint32_t q, Tif tif = Tif::Gtc) {
        OrderRequest r; r.account = acct; r.side = s; r.price = px; r.qty = q; r.tif = tif;
        return ex.submit(r);
    }
    SubmitResult market(uint32_t acct, Side s, uint32_t q) {
        OrderRequest r; r.account = acct; r.side = s; r.type = OrderType::Market; r.qty = q;
        return ex.submit(r);
    }
    SubmitResult sellStop(uint32_t acct, int32_t trigger, uint32_t q) {
        OrderRequest r; r.account = acct; r.side = Side::Sell; r.type = OrderType::Stop; r.stopPrice = trigger; r.qty = q;
        return ex.submit(r);
    }
    void tradeAt(int32_t px) {  // one share changes hands at px
        limit(mm, Side::Sell, px, 1);
        limit(taker, Side::Buy, px, 1);
    }
    SymbolStatus status() const { return ex.status(0); }
    const LogEvent* last(EvKind k) const {
        auto& v = ex.log().events();
        for (size_t i = v.size(); i-- > 0;) if (v[i].kind == (uint8_t)k) return &v[i];
        return nullptr;
    }
    size_t count(EvKind k) const {
        size_t n = 0;
        for (auto& e : ex.log().events()) n += e.kind == (uint8_t)k;
        return n;
    }
};

}  // namespace

TEST_CASE("breaker boundary on the exchange: 4.99% trades on, 5.01% halts") {
    Market m(Market::cfg());
    m.tradeAt(10000);
    m.tradeAt(10499);
    CHECK(m.status() == SymbolStatus::Open);
    m.tradeAt(10500);
    CHECK(m.status() == SymbolStatus::Open);
    m.ex.advanceTime(5 * kNsPerSec);
    m.tradeAt(10501);
    CHECK(m.status() == SymbolStatus::Halted);
    CHECK_EQ(m.ex.haltEndsAt(0), m.ex.nowNs() + 60 * kNsPerSec);
    const LogEvent* st = m.last(EvKind::Status);
    REQUIRE(st != nullptr);
    CHECK(st->aux == (int32_t)SymbolStatus::Halted);

    Market d(Market::cfg());  // downward
    d.tradeAt(10000);
    d.tradeAt(9524);
    CHECK(d.status() == SymbolStatus::Open);
    d.tradeAt(9523);
    CHECK(d.status() == SymbolStatus::Halted);
}

TEST_CASE("breaker window: moves spread over more than 5 simulated minutes do not halt") {
    Market a(Market::cfg());
    a.tradeAt(10000);
    a.ex.advanceTime(300 * kNsPerSec + 1);
    a.tradeAt(10600);  // 6% above a price that just left the window
    CHECK(a.status() == SymbolStatus::Open);

    Market b(Market::cfg());
    b.tradeAt(10000);
    b.ex.advanceTime(300 * kNsPerSec);
    b.tradeAt(10600);  // same move with the old price exactly at the window edge
    CHECK(b.status() == SymbolStatus::Halted);

    // A slow staircase: +1% per minute stays at 3% inside the 5-minute window.
    Market c(Market::cfg());
    int32_t px = 10000;
    int halts = 0;
    for (int i = 0; i < 4; ++i) { c.tradeAt(px); px += 100; c.ex.advanceTime(60 * kNsPerSec); }
    halts += c.status() == SymbolStatus::Halted;
    CHECK_EQ(halts, 0);  // 10000..10300 within the window: 3%
}

TEST_CASE("halt lasts 60 s, rejects immediate orders, then a reopening call auction") {
    Market m(Market::cfg());
    m.tradeAt(10000);
    m.ex.advanceTime(kNsPerSec);
    m.tradeAt(10600);
    REQUIRE(m.status() == SymbolStatus::Halted);
    uint64_t haltEnd = m.ex.haltEndsAt(0);
    CHECK(m.market(m.taker, Side::Buy, 1).reason == Reason::Halted);
    CHECK(m.limit(m.taker, Side::Buy, 10600, 1, Tif::Ioc).reason == Reason::Halted);
    // Limit orders collect without matching, even crossed.
    CHECK(m.limit(m.taker, Side::Buy, 10600, 10).ok());
    CHECK(m.limit(m.mm, Side::Sell, 10400, 10).ok());
    CHECK(m.ex.book(0).bestBid() == 10600 && m.ex.book(0).bestAsk() == 10400);
    size_t tradesBefore = m.count(EvKind::Trade);
    m.ex.advanceTime(59 * kNsPerSec);
    CHECK(m.status() == SymbolStatus::Halted);
    CHECK_EQ(m.count(EvKind::Trade), tradesBefore);
    m.ex.advanceTime(1 * kNsPerSec);
    CHECK(m.status() == SymbolStatus::Open);
    const LogEvent* u = m.last(EvKind::Uncross);
    REQUIRE(u != nullptr);
    // Volume 10 at both 10400 and 10600 with zero imbalance: the lowest price wins the tie.
    CHECK(u->price == 10400 && u->qty == 10 && u->timeNs == haltEnd);
    CHECK_EQ(m.count(EvKind::Trade), tradesBefore + 1);
    // The window restarted at the reopening: +4.8% from the reopening price does not halt.
    m.tradeAt(10900);
    CHECK(m.status() == SymbolStatus::Open);
    m.tradeAt(10930);  // 10930 / 10400 = +5.096%
    CHECK(m.status() == SymbolStatus::Halted);
}

TEST_CASE("halt stops a stop cascade; the pending stop fires after the reopening auction") {
    Market m(Market::cfg());
    uint32_t bidder = m.ex.openAccount(4'000'000'000ll, 0);
    uint32_t stopper = m.ex.openAccount(0, 100);
    m.tradeAt(10000);
    m.limit(bidder, Side::Buy, 9600, 5);
    m.limit(bidder, Side::Buy, 9300, 5);
    SubmitResult s1 = m.sellStop(stopper, 9600, 5);
    SubmitResult s2 = m.sellStop(stopper, 9300, 5);
    REQUIRE(s1.ok() && s2.ok());
    // Trade at 9600 (-4.2%, no halt) triggers s1, whose market sell trades at 9300 (-7.5%): halt.
    m.limit(m.mm, Side::Sell, 9600, 5);
    CHECK(m.status() == SymbolStatus::Halted);
    const Order* p2 = m.ex.book(0).find(s2.orderId);
    REQUIRE(p2 != nullptr);
    CHECK(p2->level == nullptr);  // s2 (trigger 9300 >= last 9300) was NOT triggered: halted
    CHECK(m.ex.book(0).find(s1.orderId) == nullptr);
    // Reopening auction at 9250 -> s2 triggers right after the uncross.
    m.limit(m.taker, Side::Buy, 9250, 5);
    m.limit(m.mm, Side::Sell, 9250, 5);
    m.ex.advanceTime(60 * kNsPerSec);
    CHECK(m.status() == SymbolStatus::Open);
    const LogEvent* u = m.last(EvKind::Uncross);
    const LogEvent* t = m.last(EvKind::Triggered);
    REQUIRE(u && t);
    CHECK(u->price == 9250 && t->id == s2.orderId && t->seq > u->seq);
    CHECK(m.ex.book(0).find(s2.orderId) == nullptr);
}

TEST_CASE("exchange golden 5.5: opening auction clears at 104 and settles accounts") {
    ExchangeConfig cfg = Market::cfg(true);
    cfg.maxTicks = 1024;
    Exchange ex(cfg);
    CHECK(ex.status(0) == SymbolStatus::Auction);
    uint32_t b[3], s[3];
    for (auto& a : b) a = ex.openAccount(1'000'000, 0);
    for (auto& a : s) a = ex.openAccount(0, 1000);
    auto lim = [&](uint32_t acct, Side sd, int32_t px, uint32_t q) {
        OrderRequest r; r.account = acct; r.side = sd; r.price = px; r.qty = q; return ex.submit(r);
    };
    lim(b[0], Side::Buy, 105, 100);
    lim(b[1], Side::Buy, 104, 200);
    lim(b[2], Side::Buy, 103, 150);
    lim(s[0], Side::Sell, 102, 120);
    lim(s[1], Side::Sell, 103, 180);
    lim(s[2], Side::Sell, 104, 100);
    OrderRequest mk; mk.account = b[0]; mk.type = OrderType::Market; mk.qty = 1;
    CHECK(ex.submit(mk).reason == Reason::NotImmediateInAuction);
    AuctionResult ind = ex.book(0).indicativeUncross();
    CHECK(ind.price == 104 && ind.volume == 300);
    ex.endAuction(0);
    CHECK(ex.status(0) == SymbolStatus::Open);
    const LogEvent* u = nullptr;
    for (auto& e : ex.log().events()) if (e.kind == (uint8_t)EvKind::Uncross) u = &e;
    REQUIRE(u != nullptr);
    CHECK(u->price == 104 && u->qty == 300);
    // Everyone trades at the single clearing price 104.
    CHECK_EQ(ex.account(b[0]).cash, 1'000'000 - 100 * 104);
    CHECK_EQ(ex.account(b[0]).reservedCash, 0);  // reserved at 105, refunded the difference
    CHECK_EQ(ex.account(b[1]).cash, 1'000'000 - 200 * 104);
    CHECK_EQ(ex.account(b[2]).reservedCash, 150 * 103);  // still resting
    CHECK_EQ(ex.account(s[0]).cash, 120 * 104);
    CHECK_EQ(ex.account(s[1]).cash, 180 * 104);
    CHECK_EQ(ex.account(s[2]).reservedShares[0], 100);
    CHECK(ex.book(0).bestBid() == 103 && ex.book(0).bestAsk() == 104);
    CHECK(ex.checkInvariants() == nullptr);
}

TEST_CASE("closing auction: uncross then closed; next session reopens with an auction") {
    Market m(Market::cfg());
    m.limit(m.taker, Side::Buy, 10010, 10);
    m.limit(m.mm, Side::Sell, 10020, 10);
    m.ex.beginAuction(0);
    CHECK(m.status() == SymbolStatus::Auction);
    m.limit(m.mm, Side::Sell, 10000, 4);  // crosses the resting bid, but no matching in the auction
    CHECK(m.count(EvKind::Trade) == 0);
    m.ex.endAuction(0, /*closeAfter=*/true);
    CHECK(m.status() == SymbolStatus::Closed);
    const LogEvent* u = m.last(EvKind::Uncross);
    REQUIRE(u != nullptr);
    CHECK(u->price == 10000 && u->qty == 4);  // vol 4 at 10000 and 10010; |imbalance| 6 both: lowest
    CHECK(m.limit(m.taker, Side::Buy, 10000, 1).reason == Reason::MarketClosed);
    CHECK(m.ex.modify(m.taker, 1, 10000, 1) != Reason::None);
    m.ex.beginAuction(0);  // next day's pre-open
    CHECK(m.status() == SymbolStatus::Auction);
    CHECK(m.limit(m.taker, Side::Buy, 10000, 1).ok());
    m.ex.endAuction(0);
    CHECK(m.status() == SymbolStatus::Open);
}
