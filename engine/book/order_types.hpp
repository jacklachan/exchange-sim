// Types shared by the engine book, the reference book and the exchange layer.
// Prices are integer ticks (1 tick = e.g. 0.05): floats break equality and the Fenwick index.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace es {

#if defined(ES_INVARIANTS)
inline constexpr bool kInvariants = true;
#else
inline constexpr bool kInvariants = false;
#endif

[[noreturn]] inline void assertFail(const char* cond, const char* file, int line) {
    std::fprintf(stderr, "ES_ASSERT failed: %s at %s:%d\n", cond, file, line);
    std::abort();
}
// Always-on structural assert (cheap checks). Heavy invariant sweeps are gated by kInvariants.
#define ES_ASSERT(c) do { if (!(c)) ::es::assertFail(#c, __FILE__, __LINE__); } while (0)

enum class Side : uint8_t { Buy = 0, Sell = 1, None = 2 };  // None = auction print (no aggressor)
enum class OrderType : uint8_t { Limit = 0, Market = 1, Stop = 2, StopLimit = 3 };
enum class Tif : uint8_t { Gtc = 0, Ioc = 1, Fok = 2 };

// One reason enum for done/reject codes everywhere, so the UI can show "why".
enum class Reason : uint8_t {
    None = 0,
    Filled, Cancelled, Expired,                       // Done reasons (Expired = IOC/market remainder)
    FokUnfillable, NotImmediateInAuction,             // book rejects
    UnknownOrder, StopNotModifiable,
    UnknownSymbol, UnknownAccount, BadPrice, BadQty,  // gateway rejects
    BadOrderType, InsufficientCash, InsufficientShares,
    Halted, MarketClosed, NotOwner,
};

inline Side opposite(Side s) { return s == Side::Buy ? Side::Sell : Side::Buy; }

// What a client asks the book to do. id is assigned by the gateway (exchange layer).
struct OrderSpec {
    uint64_t id = 0;
    uint64_t account = 0;
    Side side = Side::Buy;
    OrderType type = OrderType::Limit;
    Tif tif = Tif::Gtc;
    int32_t price = 0;      // limit price (Limit / StopLimit)
    int32_t stopPrice = 0;  // trigger (Stop / StopLimit)
    uint32_t qty = 0;
    uint32_t peak = 0;      // iceberg visible slice size; 0 = plain order
};

// Everything a book does is reported as a sequence of these. The differential test compares
// the engine's and the reference's sequences element by element.
enum class EvKind : uint8_t {
    Accepted = 0,  // exchange: passed the gateway (id assigned)
    Rejected,      // reason says why
    Rested,        // order now resting: price, qty (total remaining)
    Trade,         // id = buy order, otherId = sell order, side = aggressor, price, qty
    Done,          // order left the system: reason Filled/Cancelled/Expired, qty = unfilled remainder
    Refill,        // iceberg slice refilled and moved to the back of its level: qty = new visible
    Triggered,     // stop triggered: price = stop price; it now enters matching
    Modified,      // price, qty = new values
    StopPending,   // stop order parked in a stop heap: price = stop price
    Uncross,       // call auction cleared: price, qty = volume (0/0 if nothing crossed)
    Status,        // exchange: symbol status change (aux = new status)
    AccountOpened, // exchange
};

struct BookEvent {
    EvKind kind;
    Side side = Side::None;
    Reason reason = Reason::None;
    uint64_t id = 0, otherId = 0;
    int32_t price = 0;
    uint32_t qty = 0;
    bool operator==(const BookEvent&) const = default;
};

// The exchange layer listens to its books through this interface.
struct BookListener {
    virtual ~BookListener() = default;
    virtual void onEvent(const BookEvent&) {}
    // Visible depth at `price` on `side` changed by `delta` (feeds time travel).
    virtual void onDepth(Side /*side*/, int32_t /*price*/, int64_t /*delta*/) {}
    // Called just before a stop is injected; a non-None reason rejects it (e.g. margin at trigger).
    virtual Reason onTrigger(uint64_t /*id*/, Side, OrderType /*after conversion*/, uint32_t /*qty*/) {
        return Reason::None;
    }
};

}  // namespace es
