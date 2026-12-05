// Gate 4: multi-symbol exchange, gateway validation, accounts + margin, conservation,
// event log replay (byte-identical), determinism, and the threaded gateway path.
#include <cstdio>
#include <thread>

#include "engine/market/exchange.hpp"
#include "engine/market/replay.hpp"
#include "engine/market/threaded_gateway.hpp"
#include "tests/framework/test.hpp"
#include "tests/session_gen.hpp"

using namespace es;

namespace {

OrderRequest lim(uint32_t acct, uint32_t sym, Side s, int32_t px, uint32_t q, Tif tif = Tif::Gtc) {
    OrderRequest r; r.account = acct; r.symbol = sym; r.side = s; r.price = px; r.qty = q; r.tif = tif; return r;
}
OrderRequest mkt(uint32_t acct, uint32_t sym, Side s, uint32_t q) {
    OrderRequest r; r.account = acct; r.symbol = sym; r.side = s; r.type = OrderType::Market; r.qty = q; return r;
}

const LogEvent& lastOf(const Exchange& ex, EvKind k) {
    auto& v = ex.log().events();
    for (size_t i = v.size(); i-- > 0;) if (v[i].kind == (uint8_t)k) return v[i];
    static LogEvent none{};
    return none;
}

ExchangeConfig smallCfg() {
    ExchangeConfig c;
    c.symbols = 2;
    c.maxTicks = 1000;
    c.invariantEvery = 1;
    return c;
}

}  // namespace

TEST_CASE("gateway rejects with reasons") {
    Exchange ex(smallCfg());
    uint32_t a = ex.openAccount(1'000'000, 100);
    CHECK(ex.submit(lim(7, 0, Side::Buy, 100, 1)).reason == Reason::UnknownAccount);
    CHECK(ex.submit(lim(a, 5, Side::Buy, 100, 1)).reason == Reason::UnknownSymbol);
    CHECK(ex.submit(lim(a, 0, Side::Buy, 0, 1)).reason == Reason::BadPrice);
    CHECK(ex.submit(lim(a, 0, Side::Buy, 1001, 1)).reason == Reason::BadPrice);
    CHECK(ex.submit(lim(a, 0, Side::Buy, 100, 0)).reason == Reason::BadQty);
    OrderRequest m = mkt(a, 0, Side::Buy, 1);
    m.price = 50;
    CHECK(ex.submit(m).reason == Reason::BadPrice);  // market orders carry no price
    OrderRequest ice = lim(a, 0, Side::Buy, 100, 10, Tif::Ioc);
    ice.peak = 5;
    CHECK(ex.submit(ice).reason == Reason::BadOrderType);  // iceberg must be GTC limit
    ice.tif = Tif::Gtc; ice.peak = 10;
    CHECK(ex.submit(ice).reason == Reason::BadOrderType);  // slice must be < qty
    OrderRequest st; st.account = a; st.type = OrderType::Stop; st.stopPrice = 100; st.qty = 1; st.tif = Tif::Ioc;
    CHECK(ex.submit(st).reason == Reason::BadOrderType);   // stops are GTC only
    CHECK(lastOf(ex, EvKind::Rejected).reason == (uint8_t)Reason::BadOrderType);
    CHECK(ex.checkInvariants() == nullptr);
}

TEST_CASE("margin: buying power and no short selling, reservations released") {
    Exchange ex(smallCfg());
    uint32_t a = ex.openAccount(10'000, 0);  // cash in tick units
    uint32_t b = ex.openAccount(0, 50);
    CHECK(ex.submit(lim(a, 0, Side::Buy, 101, 100)).reason == Reason::InsufficientCash);  // needs 10,100
    SubmitResult ok = ex.submit(lim(a, 0, Side::Buy, 101, 99));                         // 9,999
    REQUIRE(ok.ok());
    CHECK_EQ(ex.account(a).reservedCash, 9'999);
    CHECK(ex.submit(lim(a, 0, Side::Buy, 2, 1)).reason == Reason::InsufficientCash);    // 1 left
    CHECK(ex.submit(lim(a, 0, Side::Sell, 200, 1)).reason == Reason::InsufficientShares);  // no short selling
    CHECK(ex.submit(lim(b, 1, Side::Sell, 200, 51)).reason == Reason::InsufficientShares);
    SubmitResult s1 = ex.submit(lim(b, 1, Side::Sell, 200, 30));
    REQUIRE(s1.ok());
    CHECK(ex.submit(lim(b, 1, Side::Sell, 200, 21)).reason == Reason::InsufficientShares);  // 20 unreserved
    // Modify up beyond buying power is rejected and leaves the order alone.
    CHECK(ex.modify(a, ok.orderId, 102, 99) == Reason::InsufficientCash);
    CHECK(ex.book(0).find(ok.orderId)->priceTicks == 101);
    CHECK(ex.modify(b, ok.orderId, 101, 10) == Reason::NotOwner);
    CHECK(ex.cancel(b, ok.orderId) == Reason::NotOwner);
    CHECK(ex.cancel(a, ok.orderId) == Reason::None);
    CHECK_EQ(ex.account(a).reservedCash, 0);
    CHECK(ex.cancel(a, ok.orderId) == Reason::UnknownOrder);
    CHECK(ex.cancel(b, s1.orderId) == Reason::None);
    CHECK_EQ(ex.account(b).reservedShares[1], 0);
    CHECK(ex.checkInvariants() == nullptr);
}

TEST_CASE("margin: market buy reserves the Fenwick sweep price and settles at fill prices") {
    Exchange ex(smallCfg());
    uint32_t buyer = ex.openAccount(100'000, 0);
    uint32_t seller = ex.openAccount(0, 1000);
    ex.submit(lim(seller, 0, Side::Sell, 100, 50));
    ex.submit(lim(seller, 0, Side::Sell, 105, 50));
    CHECK_EQ(ex.book(0).buySweepPrice(80), 105);
    SubmitResult r = ex.submit(mkt(buyer, 0, Side::Buy, 80));  // reserves 80 x 105, pays 50x100 + 30x105
    REQUIRE(r.ok());
    CHECK_EQ(ex.account(buyer).cash, 100'000 - 5'000 - 3'150);
    CHECK_EQ(ex.account(buyer).reservedCash, 0);
    CHECK_EQ(ex.account(buyer).shares[0], 80);
    CHECK_EQ(ex.account(seller).cash, 8'150);
    CHECK_EQ(ex.account(seller).shares[0], 920);
    CHECK_EQ(ex.account(seller).reservedShares[0], 20);  // 20 still resting at 105
    // A market buy that cannot afford even the sweep is rejected up front.
    uint32_t poor = ex.openAccount(100, 0);
    CHECK(ex.submit(mkt(poor, 0, Side::Buy, 10)).reason == Reason::InsufficientCash);
    CHECK(ex.checkInvariants() == nullptr);
}

TEST_CASE("margin: stop-market buy checked at trigger time, rejected with a reason") {
    Exchange ex(smallCfg());
    uint32_t poor = ex.openAccount(1'000, 0);
    uint32_t mm = ex.openAccount(10'000'000, 1000);
    OrderRequest st;
    st.account = poor; st.type = OrderType::Stop; st.side = Side::Buy; st.stopPrice = 100; st.qty = 50;
    SubmitResult s = ex.submit(st);  // nothing reserved yet: trigger price unknown
    REQUIRE(s.ok());
    ex.submit(lim(mm, 0, Side::Sell, 100, 10));
    ex.submit(lim(mm, 0, Side::Sell, 101, 100));
    ex.submit(lim(mm, 0, Side::Buy, 100, 10));  // trade at 100 triggers the stop; 50 x 101 > 1,000
    const LogEvent& rej = lastOf(ex, EvKind::Rejected);
    CHECK(rej.id == s.orderId && rej.reason == (uint8_t)Reason::InsufficientCash);
    CHECK(ex.book(0).find(s.orderId) == nullptr);
    CHECK_EQ(ex.account(poor).cash, 1'000);
    CHECK(ex.checkInvariants() == nullptr);
}

TEST_CASE("multi-symbol: books are independent; trades log both accounts") {
    Exchange ex(smallCfg());
    uint32_t a = ex.openAccount(1'000'000, 100);
    uint32_t b = ex.openAccount(1'000'000, 100);
    ex.submit(lim(a, 0, Side::Sell, 100, 10));
    ex.submit(lim(a, 1, Side::Sell, 300, 10));
    ex.submit(lim(b, 1, Side::Buy, 300, 4));
    const LogEvent& t = lastOf(ex, EvKind::Trade);
    CHECK(t.symbol == 1 && t.price == 300 && t.qty == 4 && t.account == b && t.aux == (int32_t)a);
    CHECK(ex.book(0).bestAsk() == 100 && ex.book(1).bestAsk() == 300);
    CHECK(ex.book(0).find(t.otherId) == nullptr);  // ids are global; the order lives in book 1
    CHECK_EQ(ex.account(b).shares[1], 104);
    CHECK_EQ(ex.account(b).shares[0], 100);
}

TEST_CASE("conservation + all invariants after every command (40k random commands, 3 symbols)") {
    ExchangeConfig cfg;
    cfg.symbols = 3;
    cfg.maxTicks = 2048;
    cfg.invariantEvery = 1;  // aborts with the broken invariant's name if anything is off
    Exchange ex(cfg);
    th::SessionGen gen(11, false);
    gen.setup(ex, 20);
    for (int i = 0; i < 40'000; ++i) gen.step(ex);
    CHECK(ex.checkInvariants() == nullptr);
    long trades = 0;
    for (auto& e : ex.log().events()) trades += e.kind == (uint8_t)EvKind::Trade;
    CHECK(trades > 5000);
}

TEST_CASE("conservation: 400k random commands with auctions and halts, checked every 500") {
    ExchangeConfig cfg;
    cfg.symbols = 4;
    cfg.maxTicks = 2048;
    cfg.invariantEvery = 500;
    Exchange ex(cfg);
    th::SessionGen gen(12, true);
    gen.setup(ex, 30);
    for (int i = 0; i < 400'000; ++i) gen.step(ex);
    CHECK(ex.checkInvariants() == nullptr);
    long halts = 0, uncrossed = 0, trades = 0, marginRejects = 0;
    for (auto& e : ex.log().events()) {
        halts += e.kind == (uint8_t)EvKind::Status && e.aux == (int32_t)SymbolStatus::Halted;
        uncrossed += e.kind == (uint8_t)EvKind::Uncross && e.qty > 0;
        trades += e.kind == (uint8_t)EvKind::Trade;
        marginRejects += e.kind == (uint8_t)EvKind::Rejected &&
                         (e.reason == (uint8_t)Reason::InsufficientCash || e.reason == (uint8_t)Reason::InsufficientShares);
    }
    std::printf("    trades=%ld halts=%ld auctionsUncrossed=%ld marginRejects=%ld simTime=%llus\n", trades, halts, uncrossed,
                marginRejects, (unsigned long long)(ex.nowNs() / kNsPerSec));
    CHECK(trades > 50'000 && halts > 5 && uncrossed > 20 && marginRejects > 100);
}

TEST_CASE("replay: saved session replays to a byte-identical event log") {
    ExchangeConfig cfg;
    cfg.symbols = 3;
    cfg.maxTicks = 2048;
    Exchange ex(cfg);
    th::SessionGen gen(21, true);
    gen.setup(ex, 15);
    for (int i = 0; i < 100'000; ++i) gen.step(ex);
    Session s{cfg, ex.commands()};
    std::string path = "replay_test_session.bin";
    REQUIRE(saveSession(path, s));
    Session loaded;
    REQUIRE(loadSession(path, loaded));
    std::remove(path.c_str());
    CHECK_EQ(loaded.commands.size(), s.commands.size());
    auto again = replay(loaded);
    CHECK(again->log().sameBytes(ex.log()));
    CHECK_EQ(again->log().hash(), ex.log().hash());
    CHECK(again->commands().size() == ex.commands().size());
    std::printf("    %zu commands -> %zu events, hash %016llx\n", ex.commands().size(), ex.log().size(),
                (unsigned long long)ex.log().hash());
}

TEST_CASE("determinism: same seed same log hash, different seed different hash") {
    auto run = [](uint64_t seed) {
        ExchangeConfig cfg;
        cfg.symbols = 2;
        Exchange ex(cfg);
        th::SessionGen gen(seed, true);
        gen.setup(ex, 10);
        for (int i = 0; i < 50'000; ++i) gen.step(ex);
        return ex.log().hash();
    };
    uint64_t h1 = run(5), h2 = run(5), h3 = run(6);
    CHECK_EQ(h1, h2);
    CHECK(h1 != h3);
}

TEST_CASE("threaded gateway: commands through the SPSC ring give the same log as one thread") {
    ExchangeConfig cfg;
    cfg.symbols = 3;
    Exchange ref(cfg);
    th::SessionGen gen(31, true);
    gen.setup(ref, 12);
    for (int i = 0; i < 200'000; ++i) gen.step(ref);
    Exchange ex(cfg);
    {
        ThreadedGateway gw(ex, 1024);
        std::thread producer([&] { for (const Command& c : ref.commands()) gw.post(c); });
        producer.join();
        gw.stop();
    }
    CHECK_EQ(ex.commands().size(), ref.commands().size());
    CHECK(ex.log().sameBytes(ref.log()));
}
