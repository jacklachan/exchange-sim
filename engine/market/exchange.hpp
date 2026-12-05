// Exchange facade: N symbols' books, accounts + margin, gateway validation, call auctions,
// circuit breakers, the simulated clock, the command log (input) and the event log (output).
//
// Single-threaded and deterministic: the same config + the same command sequence always gives
// the same event log bytes. Concurrency lives outside (ThreadedGateway feeds commands through an
// SPSC ring into apply()). This is the API later phases (bots, scenarios, WASM bindings, UI)
// build on.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "engine/book/order_book.hpp"
#include "engine/ds/hash_map.hpp"
#include "engine/market/accounts.hpp"
#include "engine/market/circuit_breaker.hpp"
#include "engine/market/command.hpp"
#include "engine/market/event_log.hpp"
#include "engine/market/gateway.hpp"
#include "engine/sim/clock.hpp"

namespace es {

enum class SymbolStatus : uint8_t { Open = 0, Auction = 1, Halted = 2, Closed = 3 };

struct ExchangeConfig {
    uint32_t symbols = 6;
    int32_t maxTicks = 4096;                 // prices are ticks 1..maxTicks
    uint32_t maxQty = 1'000'000;
    uint64_t breakerWindowNs = 300 * kNsPerSec;  // 5 simulated minutes
    uint32_t breakerBps = 500;               // 5.00%
    uint64_t haltNs = 60 * kNsPerSec;        // halt length before the reopening auction
    bool startInAuction = false;             // pre-open call auction on every symbol
    uint32_t invariantEvery = 0;             // >0: full checkInvariants() after every N commands (ES_INVARIANTS builds)
};

// Receives every change of visible book depth (time travel). `seq` is the log position the
// change belongs to: the event that describes it (Rested, Done, Modified, Refill), or for a fill
// the event right after its Trade. At every command boundary the depth is exact.
struct DepthObserver {
    virtual ~DepthObserver() = default;
    virtual void onDepth(uint32_t sym, Side side, int32_t price, int64_t delta, uint64_t seq) = 0;
};

struct SubmitResult {
    uint64_t orderId = 0;  // 0 when rejected at the gateway
    Reason reason = Reason::None;
    bool ok() const { return reason == Reason::None; }
};

class Exchange : private BookListener {
public:
    explicit Exchange(const ExchangeConfig& cfg = {});
    Exchange(const Exchange&) = delete;  // books hold a pointer back to us
    Exchange& operator=(const Exchange&) = delete;

    // ---- commands (each is recorded in commands()) ----------------------------------------
    uint32_t openAccount(int64_t cash, int64_t sharesPerSymbol);
    SubmitResult submit(const OrderRequest& r);
    Reason cancel(uint32_t account, uint64_t orderId);
    Reason modify(uint32_t account, uint64_t orderId, int32_t newPrice, uint32_t newQty);
    void advanceTime(uint64_t dtNs);              // fires halt reopenings that fall due
    void beginAuction(uint32_t symbol);           // Open/Closed -> Auction (orders collect)
    void endAuction(uint32_t symbol, bool closeAfter = false);  // uncross -> Open (or Closed)
    void apply(const Command& c);                 // replay / ring-buffer entry point

    // ---- queries --------------------------------------------------------------------------
    const ExchangeConfig& config() const { return cfg_; }
    uint64_t nowNs() const { return clock_.nowNs; }
    uint32_t symbolCount() const { return cfg_.symbols; }
    SymbolStatus status(uint32_t sym) const { return syms_[sym].status; }
    uint64_t haltEndsAt(uint32_t sym) const { return syms_[sym].haltEnd; }
    const OrderBook& book(uint32_t sym) const { return *syms_[sym].book; }
    const CircuitBreaker& breaker(uint32_t sym) const { return syms_[sym].breaker; }
    size_t accountCount() const { return accounts_.size(); }
    const Account& account(uint32_t id) const { return accounts_[id]; }
    const EventLog& log() const { return log_; }
    const std::vector<Command>& commands() const { return commands_; }
    void setDepthObserver(DepthObserver* o) { depthObs_ = o; }  // nullptr = off

    // Section 8 invariants for every book plus account conservation and reservations.
    // nullptr when all hold. O(symbols * P + orders + accounts * symbols).
    const char* checkInvariants() const;

private:
    struct OrderMeta {       // exchange-side facts about an open order
        uint32_t account = 0, symbol = 0;
        Side side = Side::Buy;
        int32_t resPrice = 0;  // cash reserved per share (buys)
    };
    struct SymbolState {
        std::unique_ptr<OrderBook> book;
        CircuitBreaker breaker;
        SymbolStatus status = SymbolStatus::Open;
        uint64_t haltEnd = 0;
        bool tripped = false;
    };

    void onEvent(const BookEvent& e) override;
    void onDepth(Side side, int32_t price, int64_t delta) override {
        if (depthObs_) depthObs_->onDepth(cur_, side, price, delta, log_.size());
    }
    Reason onTrigger(uint64_t id, Side side, OrderType type, uint32_t qty) override;

    void record(const Command& c);
    void logEvent(EvKind k, uint32_t sym, uint32_t account, Side side, Reason r, uint64_t id, int32_t px,
                  uint32_t qty, int32_t aux = 0, uint8_t type = 0, uint64_t other = 0);
    void reject(const OrderRequest& r, Reason why);
    void setStatus(uint32_t sym, SymbolStatus s);
    void afterBookCall(uint32_t sym);  // turns a tripped breaker into a halt
    void release(const OrderMeta& m, uint32_t qty);
    void maybeCheck();

    ExchangeConfig cfg_;
    SimClock clock_;
    std::vector<SymbolState> syms_;
    std::vector<Account> accounts_;
    HashMap<OrderMeta> metas_;
    EventLog log_;
    std::vector<Command> commands_;
    uint64_t nextOrderId_ = 1;
    uint32_t cur_ = 0;                // symbol whose book is currently calling us back
    int64_t totalCash_ = 0;           // conservation targets
    std::vector<int64_t> totalShares_;
    DepthObserver* depthObs_ = nullptr;
};

}  // namespace es
