// Gate 7: bots + the six scenario presets. Each preset's event-log hash after its fixed run
// length must match the recorded golden value (so the demo cannot silently change), and each
// preset must actually show its feature (auction cleared, cascade + halt + reopening, rejects,
// cancel rate, ...). Also smoke tests of the Simulation facade's snapshot API.
#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

#include "engine/market/replay.hpp"
#include "engine/sim/simulation.hpp"
#include "tests/framework/test.hpp"

using namespace es;

namespace {

constexpr uint64_t S = kNsPerSec;

// Recorded once from a clean run; change only for a deliberate behaviour change (and say why
// in docs/PROGRESS.md).
constexpr uint64_t kGolden[kScenarioCount + 1] = {
    0,
    0x6072e99e2848aa51ull,  // 1 Opening bell
    0xaaea8b33b1f95b13ull,  // 2 Normal day
    0xa5deefc023d92898ull,  // 3 Flash crash
    0x5b351eb0531d3a98ull,  // 4 Fat finger
    0xc4df64c0438c5aafull,  // 5 Cancel storm
    0xe7485e6088903108ull,  // 6 Free play
};

std::unique_ptr<Simulation> runPreset(int id) {
    auto sim = std::make_unique<Simulation>();
    REQUIRE(sim->load(id));
    sim->run(makeScenario(id).goldenNs);
    uint64_t h = sim->exchange().log().hash();
    std::printf("    scenario %d '%s': %zu commands, %zu events, hash 0x%016llx\n", id, sim->scenarioName().c_str(),
                sim->exchange().commands().size(), sim->exchange().log().size(), (unsigned long long)h);
    CHECK_EQ(h, kGolden[id]);
    CHECK(sim->exchange().checkInvariants() == nullptr);
    return sim;
}

const std::vector<LogEvent>& events(const Simulation& sim) { return sim.exchange().log().events(); }
bool is(const LogEvent& e, EvKind k) { return e.kind == (uint8_t)k; }

}  // namespace

TEST_CASE("scenario 1 opening bell: 30 s pre-open, then every symbol's opening auction clears") {
    auto sim = runPreset(1);
    for (uint32_t s = 0; s < 6; ++s) {
        bool cleared = false;
        long tradesBefore = 0, tradesAfter = 0;
        for (auto& e : events(*sim)) {
            if (e.symbol != s) continue;
            if (is(e, EvKind::Uncross) && e.timeNs == 30 * S && e.qty > 0 && e.price > 0) cleared = true;
            if (is(e, EvKind::Trade)) (e.timeNs < 30 * S ? tradesBefore : tradesAfter)++;
        }
        CHECK(cleared);
        CHECK_EQ(tradesBefore, 0);  // nothing matches during the pre-open
        CHECK(tradesAfter > 10);
        CHECK(sim->exchange().status(s) == SymbolStatus::Open);
    }
}

TEST_CASE("scenario 1: auction view shows crossing demand/supply curves during the pre-open") {
    Simulation sim;
    REQUIRE(sim.load(1));
    sim.run(29 * S);
    AuctionView a = sim.auction(0);
    CHECK(a.inAuction);
    CHECK(a.indicative.price > 0 && a.indicative.volume > 0);
    REQUIRE(a.curve.size() > 3);
    bool monotone = true, hasClearing = false;
    for (size_t i = 1; i < a.curve.size(); ++i)
        monotone &= a.curve[i].price > a.curve[i - 1].price && a.curve[i].demand <= a.curve[i - 1].demand &&
                    a.curve[i].supply >= a.curve[i - 1].supply;
    for (auto& p : a.curve) hasClearing |= p.price == a.indicative.price && std::min(p.demand, p.supply) == a.indicative.volume;
    CHECK(monotone);
    CHECK(hasClearing);
}

TEST_CASE("scenario 2 normal day: all six stocks and all five bot kinds active; analytics populated") {
    auto sim = runPreset(2);
    std::vector<long> trades(6, 0), acceptedByKind(5, 0);
    std::vector<int> kindOf(sim->accounts().size(), -1);
    for (auto& b : sim->bots()) kindOf[b->account] = (int)b->kind;
    long cancels = 0, messages = 0;
    for (auto& e : events(*sim)) {
        if (is(e, EvKind::Trade)) trades[e.symbol]++;
        if (is(e, EvKind::Accepted) && kindOf[e.account] >= 0) acceptedByKind[kindOf[e.account]]++;
        cancels += is(e, EvKind::Done) && e.reason == (uint8_t)Reason::Cancelled;
    }
    for (auto& c : sim->exchange().commands()) messages += c.type == (uint8_t)CmdType::Submit || c.type == (uint8_t)CmdType::Cancel;
    std::printf("    trades/symbol %ld %ld %ld %ld %ld %ld; cancels %ld of %ld order messages\n", trades[0], trades[1],
                trades[2], trades[3], trades[4], trades[5], cancels, messages);
    for (long t : trades) CHECK(t > 100);
    for (long a : acceptedByKind) CHECK(a > 0);
    for (uint32_t s = 0; s < 6; ++s) CHECK(sim->exchange().status(s) == SymbolStatus::Open);  // a calm day: no halts
    CHECK_EQ(sim->movers(6).size(), 6u);
    auto board = sim->leaderboard(1000);
    CHECK_EQ(board.size(), sim->accounts().size());
    for (size_t i = 1; i < board.size(); ++i) CHECK(board[i - 1].pnl >= board[i].pnl);
    CHECK(sim->humanRank() >= 1 && sim->humanRank() <= board.size());
    auto cs = sim->candles(0);
    CHECK(cs.size() >= 12);  // 60 s in 5 s buckets
    Candle all;
    for (auto& c : cs) all = Candle::merge(all, c.candle);
    CHECK(sim->rangeQuery(0, 0, cs.size() - 1) == all);
}

TEST_CASE("scenario 3 flash crash: whale iceberg, stop cascade, breaker halt, reopening auction 60 s later") {
    auto sim = runPreset(3);
    const auto& ev = events(*sim);
    uint64_t whaleId = 0, haltAt = 0, reopenAt = 0;
    long triggeredBeforeHalt = 0, refills = 0, tradesAfterReopen = 0;
    std::vector<uint64_t> uncrossTimes;
    for (auto& e : ev) {
        if (e.symbol != 0) continue;
        if (is(e, EvKind::Accepted) && e.otherId == 500 && e.qty == 30'000) whaleId = e.id;  // otherId = iceberg peak
        if (is(e, EvKind::Status) && e.aux == (int32_t)SymbolStatus::Halted && !haltAt) haltAt = e.timeNs;
        if (is(e, EvKind::Status) && e.aux == (int32_t)SymbolStatus::Open && haltAt && !reopenAt) reopenAt = e.timeNs;
        if (is(e, EvKind::Triggered) && !haltAt && whaleId) triggeredBeforeHalt++;
        if (is(e, EvKind::Refill) && e.id == whaleId) refills++;
        if (is(e, EvKind::Uncross) && e.qty > 0) uncrossTimes.push_back(e.timeNs);  // logged just before Status Open
        if (is(e, EvKind::Trade) && reopenAt && e.timeNs > reopenAt) tradesAfterReopen++;
    }
    std::printf("    whale id %llu, halt at %.3f s, reopen at %.3f s, stops triggered before halt %ld, whale refills %ld\n",
                (unsigned long long)whaleId, haltAt / 1e9, reopenAt / 1e9, triggeredBeforeHalt, refills);
    CHECK(whaleId != 0);
    CHECK(haltAt >= 20 * S && haltAt < 21 * S);   // the crash halts the target stock right after the whale
    CHECK_EQ(reopenAt, haltAt + 60 * S);
    CHECK(std::find(uncrossTimes.begin(), uncrossTimes.end(), reopenAt) != uncrossTimes.end());
    CHECK(triggeredBeforeHalt >= 3);               // a cascade, not a single stop
    CHECK(refills > 0);                            // the iceberg showed slice after slice
    CHECK(tradesAfterReopen > 10);
    for (uint32_t s = 1; s < 6; ++s) CHECK(sim->exchange().status(s) == SymbolStatus::Open);
}

TEST_CASE("scenario 3: status view counts down the halt") {
    Simulation sim;
    REQUIRE(sim.load(3));
    sim.run(50 * S);
    StatusView st = sim.status(0);
    CHECK(st.status == SymbolStatus::Halted);
    CHECK(st.haltRemainingNs > 0 && st.haltRemainingNs < 60 * S);
    CHECK_EQ(st.haltEndsAtNs, sim.nowNs() + st.haltRemainingNs);
}

TEST_CASE("scenario 4 fat finger: FOK rejected by the Fenwick check, over-buying-power order rejected by margin") {
    auto sim = runPreset(4);
    uint32_t fat = (uint32_t)sim->accounts().size() - 1;
    bool fok = false, margin = false;
    long fatTrades = 0;
    for (auto& e : events(*sim)) {
        if (is(e, EvKind::Rejected) && e.account == fat && e.reason == (uint8_t)Reason::FokUnfillable && e.timeNs == 10 * S) fok = true;
        if (is(e, EvKind::Rejected) && e.account == sim->humanAccount() && e.reason == (uint8_t)Reason::InsufficientCash && e.timeNs == 15 * S) margin = true;
        if (is(e, EvKind::Trade) && (e.account == fat || (uint32_t)e.aux == fat)) fatTrades++;
    }
    CHECK(fok);
    CHECK(margin);
    CHECK_EQ(fatTrades, 0);
    CHECK_EQ(sim->exchange().account(fat).reservedCash, 0);  // the FOK left no reservation behind
}

TEST_CASE("scenario 5 cancel storm: tens of thousands of cancels per simulated second") {
    auto sim = runPreset(5);
    std::vector<long> perSec(3, 0);
    for (auto& e : events(*sim))
        if (is(e, EvKind::Done) && e.reason == (uint8_t)Reason::Cancelled && e.symbol == 0 && e.timeNs < 3 * S) perSec[e.timeNs / S]++;
    std::printf("    ACME cancels per second: %ld %ld %ld\n", perSec[0], perSec[1], perSec[2]);
    for (long c : perSec) CHECK(c >= 20'000);
    BookView b = sim->book(0);
    CHECK(b.bestBid > 0 && b.bestAsk > b.bestBid);
}

TEST_CASE("scenario 6 free play: human starts with a balance, can trade, and is ranked") {
    auto sim = runPreset(6);
    const LogEvent& opened = events(*sim)[0];
    CHECK(is(opened, EvKind::AccountOpened) && opened.account == sim->humanAccount() && opened.id == 10'000'000 && opened.otherId == 1000);
    uint32_t rankBefore = sim->humanRank();
    CHECK(rankBefore >= 1);
    BookView b = sim->book(0);
    REQUIRE(b.bestAsk > 0);
    SubmitResult r = sim->placeHumanOrder(limitOrder(0, 0, Side::Buy, b.bestAsk, 10));
    CHECK(r.ok());
    const LogEvent* fill = nullptr;
    for (auto& e : events(*sim)) if (is(e, EvKind::Trade) && e.id == r.orderId) fill = &e;
    REQUIRE(fill != nullptr);
    CHECK_EQ(fill->account, sim->humanAccount());
    CHECK_EQ(sim->exchange().account(0).shares[0], 1010);
    // A resting human order is outlined on the ladder and can be cancelled.
    SubmitResult rest = sim->placeHumanOrder(limitOrder(0, 0, Side::Buy, b.bestBid - 20, 7));
    REQUIRE(rest.ok());
    uint64_t humanQty = 0;
    for (auto& l : sim->book(0, 100).bids) humanQty += l.humanQty;
    CHECK_EQ(humanQty, 7u);
    CHECK(sim->cancelHumanOrder(rest.orderId) == Reason::None);
}

TEST_CASE("simulation: a preset is reproducible, and its command log replays to the same bytes") {
    Simulation a, b;
    REQUIRE(a.load(2));
    REQUIRE(b.load(2));
    a.run(10 * S);
    while (b.nextActionNs() <= 10 * S) REQUIRE(b.step());  // stepping == running
    b.run(10 * S - b.nowNs());
    CHECK_EQ(a.exchange().log().hash(), b.exchange().log().hash());
    Session s{makeScenario(2).config, a.exchange().commands()};
    CHECK(replay(s)->log().sameBytes(a.exchange().log()));
}

TEST_CASE("simulation: snapshots - ladder order, tape, time travel and engine stats") {
    Simulation sim;
    REQUIRE(sim.load(2));
    sim.run(20 * S);
    BookView b = sim.book(1, 20);
    REQUIRE(!b.bids.empty() && !b.asks.empty());
    for (size_t i = 1; i < b.bids.size(); ++i) CHECK(b.bids[i].price < b.bids[i - 1].price);
    for (size_t i = 1; i < b.asks.size(); ++i) CHECK(b.asks[i].price > b.asks[i - 1].price);
    CHECK(b.bids[0].price == b.bestBid && b.asks[0].price == b.bestAsk && b.bestBid < b.bestAsk);
    auto tape = sim.recentTrades(50, 1);
    REQUIRE(tape.size() == 50);
    for (size_t i = 1; i < tape.size(); ++i) CHECK(tape[i].seq < tape[i - 1].seq && tape[i].symbol == 1);
    // Time travel: the current book equals the depth "at" the last event.
    DepthView now = sim.depthAt(1, sim.exchange().log().size() - 1, 20);
    REQUIRE_EQ(now.bids.size(), b.bids.size());
    for (size_t i = 0; i < b.bids.size(); ++i) CHECK(now.bids[i].first == b.bids[i].price && (uint64_t)now.bids[i].second == b.bids[i].qty);
    DepthView past = sim.depthAt(1, sim.seqAtTime(5 * S), 20);
    CHECK(!past.fromReplay && past.timeNs <= 5 * S && !past.bids.empty());
    EngineStats st = sim.stats();
    CHECK(st.trades > 0 && st.cancels > 0 && st.restingOrders > 0 && st.bidTreeHeight.size() == 6);
    CHECK(st.events == sim.exchange().log().size() && st.bots == sim.bots().size());
    sim.setTracing(true);
    sim.step();
    if constexpr (!BookTrace::enabled) {
        CHECK(sim.lastTrace().empty());  // default build: hooks compiled out
    } else {                             // ES_TRACE build: an action that touches the book is traced
        for (int i = 0; i < 1000 && sim.lastTrace().empty(); ++i) sim.step();
        CHECK(!sim.lastTrace().empty());
        sim.setTracing(false);
        sim.step();
        CHECK(gTraceSink == nullptr);
    }
}
