// Simulation facade for the UI / WASM bindings: one Exchange + the bots + a scenario preset +
// live analytics, behind a small API. Plain C++ (no threads, files, clocks or OS calls), so it
// compiles unchanged under Emscripten.
//
//   load(id)        reset everything and start scenario 1..6 (spec 6.3)
//   step()          process the next scheduled action: one bot wake or one scripted injection
//   run(simNs)      process every action due in the next simNs of simulated time
//   placeHumanOrder / cancelHumanOrder   the human player's orders (same gateway as bots)
//   book(), recentTrades(), candles(), rangeQuery(), movers(), leaderboard(), status(),
//   auction(), depthAt(), stats()        snapshot queries (copies, safe to hand to JS)
//
// Scheduling: bots sit in an indexed min-heap keyed by next wake time (ties: lower bot index);
// injections are a time-sorted list and run before a bot due at the same instant. Before each
// action the exchange clock is advanced to the action's time (an AdvanceTime command), so the
// command log alone replays the whole run.
//
// Analytics are fed from the event log after every action: candles per symbol (segment tree),
// top movers (indexed max-heap on |% change| vs the reference price), leaderboard
// (order-statistic tree on P&L = equity now - equity at the reference prices), and time travel
// (persistent segment trees, fed by the exchange's depth observer).
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "engine/ds/indexed_heap.hpp"
#include "engine/ds/order_stat_tree.hpp"
#include "engine/ds/segment_tree.hpp"
#include "engine/ds/trace.hpp"
#include "engine/market/exchange.hpp"
#include "engine/sim/bots.hpp"
#include "engine/sim/rng.hpp"
#include "engine/sim/time_travel.hpp"

namespace es {

class Simulation;

struct SymbolInfo {
    std::string name;
    int32_t refPrice;  // ticks; previous close: movers and P&L are measured against it
};

// A scenario preset: seed + exchange config + symbols + setup (accounts, bots, scripted
// injections). Built by makeScenario() in scenarios.cpp.
struct Scenario {
    int id = 0;
    std::string name;
    uint64_t seed = 1;
    ExchangeConfig config;
    std::vector<SymbolInfo> symbols;
    uint64_t goldenNs = 0;                      // fixed run length used by the golden-hash test
    std::function<void(Simulation&)> setup;
};
Scenario makeScenario(int id);                  // id 1..6; id 0 / unknown -> name empty
inline constexpr int kScenarioCount = 6;

// ---- snapshot shapes ---------------------------------------------------------------------------
struct LevelView { int32_t price; uint64_t qty; uint32_t orders; uint64_t humanQty; };  // qty = visible
struct BookView {
    uint32_t symbol = 0;
    SymbolStatus status = SymbolStatus::Open;
    int32_t last = 0, bestBid = 0, bestAsk = 0;  // 0 = none
    std::vector<LevelView> bids, asks;           // best first
};
struct TradeView {
    uint64_t seq, timeNs;
    uint32_t symbol;
    int32_t price;
    uint32_t qty;
    Side aggressor;                              // None = auction print
    uint32_t buyer, seller;
    uint64_t buyId, sellId;
};
struct CandleView { uint64_t startNs; Candle candle; };
struct MoverView { uint32_t symbol; int32_t price, refPrice, changeBps; };
struct LeaderView { uint32_t rank, account; int64_t pnl, equity; std::string name; bool human; };
struct StatusView {
    uint32_t symbol;
    SymbolStatus status;
    uint64_t haltEndsAtNs, haltRemainingNs;      // 0 unless halted
    int32_t windowMin, windowMax;                // circuit-breaker window (0 if empty)
};
struct AuctionPoint { int32_t price; uint64_t demand, supply; };  // demand(p) = buy qty >= p, supply(p) = sell qty <= p
struct AuctionView {
    bool inAuction = false;
    AuctionResult indicative;                    // price 0 = nothing would cross
    std::vector<AuctionPoint> curve;             // ascending price, at every resting price
};
struct DepthView {
    uint64_t seq = 0, timeNs = 0;
    bool fromReplay = false;                     // older than time-travel history: rebuilt by replay
    std::vector<std::pair<int32_t, int64_t>> bids, asks;  // (price, visible qty), best first
};
struct EngineStats {
    uint64_t nowNs, commands, events, trades, cancels, rejects, restingOrders, stopOrders;
    uint32_t accounts, bots;
    std::vector<int> bidTreeHeight, askTreeHeight;  // per symbol
    uint64_t timeTravelVersions, timeTravelNodes, timeTravelOldestSeq;
};
struct AccountInfo { std::string name; bool human; int64_t startEquity; };

class Simulation {
public:
    Simulation() = default;
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;

    // ---- control ------------------------------------------------------------------------------
    bool load(int scenarioId);                   // false for an unknown id
    bool step();                                 // false if nothing is scheduled
    void run(uint64_t simNs);
    uint64_t nextActionNs() const;               // time of the next step(); UINT64_MAX if none
    void setCandleNs(uint64_t ns) { candleNs_ = ns; }  // takes effect on the next load()
    void setTracing(bool on) { tracing_ = on; }  // records structure traces during step() / human orders
    const std::vector<TraceRecord>& lastTrace() const { return trace_; }  // of the last traced action

    // ---- human player -------------------------------------------------------------------------
    uint32_t humanAccount() const { return human_; }
    SubmitResult placeHumanOrder(OrderRequest r);  // r.account is overwritten with the human's
    Reason cancelHumanOrder(uint64_t orderId);

    // ---- snapshots ----------------------------------------------------------------------------
    int scenarioId() const { return scenario_.id; }
    const std::string& scenarioName() const { return scenario_.name; }
    uint64_t nowNs() const { return ex_->nowNs(); }
    const std::vector<SymbolInfo>& symbols() const { return scenario_.symbols; }
    BookView book(uint32_t sym, size_t levels = 20) const;
    std::vector<TradeView> recentTrades(size_t maxN, int symbol = -1) const;  // newest first
    uint64_t candleNs() const { return candleNs_; }
    std::vector<CandleView> candles(uint32_t sym, size_t from = 0, size_t count = SIZE_MAX) const;
    Candle rangeQuery(uint32_t sym, size_t fromBucket, size_t toBucket) const;  // O(log N)
    std::vector<MoverView> movers(size_t n) const;                 // largest |change| first
    std::vector<LeaderView> leaderboard(size_t n) const;           // rank 1 first
    uint32_t humanRank() const;
    StatusView status(uint32_t sym) const;
    AuctionView auction(uint32_t sym, size_t maxPoints = 200) const;
    DepthView depthAt(uint32_t sym, uint64_t seq, size_t levels = 20);
    uint64_t seqAtTime(uint64_t ns) const;                         // last event at or before ns
    EngineStats stats() const;
    const Exchange& exchange() const { return *ex_; }
    const std::vector<AccountInfo>& accounts() const { return accounts_; }
    const std::vector<std::unique_ptr<Bot>>& bots() const { return bots_; }

    // ---- scenario building (used by Scenario::setup) --------------------------------------------
    uint32_t addAccount(std::string name, int64_t cash, int64_t sharesPerSymbol, bool human = false);
    void addBot(std::unique_ptr<Bot> b);
    void schedule(uint64_t atNs, std::function<void(Exchange&)> fn);
    Exchange& mutableExchange() { return *ex_; }

private:
    struct Injection { uint64_t atNs; std::function<void(Exchange&)> fn; };
    struct SymState {
        SegmentTree<Candle> candles;
        SymbolStatus lastStatus = SymbolStatus::Open;
        uint64_t haltStartBucket = 0;
    };

    void advanceTo(uint64_t t);
    void ingest();                    // feed new log events into the analytics
    void refreshLeaderboard();
    int64_t equity(uint32_t acct) const;
    int32_t markPrice(uint32_t sym) const;
    void beginTrace();
    void endTrace();

    Scenario scenario_;
    std::unique_ptr<Exchange> ex_ = std::make_unique<Exchange>();
    Rng rng_;
    std::vector<std::unique_ptr<Bot>> bots_;
    IndexedHeap<uint64_t> wake_;      // bot index -> next wake time
    std::vector<Injection> injections_;
    size_t nextInjection_ = 0;
    uint32_t human_ = 0;
    std::vector<AccountInfo> accounts_;

    uint64_t candleNs_ = 5 * kNsPerSec;
    std::vector<SymState> syms_;
    IndexedHeap<int64_t, std::greater<int64_t>> movers_;  // symbol -> |change bps|
    OrderStatTree board_;             // account -> P&L
    TimeTravel timeTravel_;
    size_t ingested_ = 0;
    uint64_t trades_ = 0, cancels_ = 0, rejects_ = 0;

    bool tracing_ = false;
    std::vector<TraceRecord> trace_;
};

}  // namespace es
