// Append-only event log of fixed-format 56-byte records, with a running FNV-1a 64-bit hash.
// Records are plain bytes with no implicit padding, so "same seed => same bytes" is checkable
// by comparing hashes. Byte order is the host's; x86-64 and WASM are both little-endian.
#pragma once
#include <bit>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

#include "engine/book/order_types.hpp"

namespace es {

static_assert(std::endian::native == std::endian::little, "event log assumes little-endian");

struct LogEvent {
    uint64_t seq;       // position in the log (0, 1, 2, ...)
    uint64_t timeNs;    // simulated time
    uint64_t id;        // order id (buy order id for trades)
    uint64_t otherId;   // sell order id for trades, else 0
    uint32_t account;   // owner account (buyer for trades)
    uint32_t symbol;
    int32_t price;      // ticks
    uint32_t qty;
    int32_t aux;        // kind-specific: seller account (Trade), stop price (Accepted/Rejected),
                        // new SymbolStatus (Status). AccountOpened: id = cash, otherId = shares.
    uint8_t kind;       // EvKind
    uint8_t side;       // Side (aggressor side for trades)
    uint8_t reason;     // Reason
    uint8_t type;       // OrderType for Accepted, Tif in high nibble
};
static_assert(sizeof(LogEvent) == 56);
static_assert(std::has_unique_object_representations_v<LogEvent>, "no padding allowed");

inline constexpr uint64_t kFnvOffset = 14695981039346656037ull;
inline constexpr uint64_t kFnvPrime = 1099511628211ull;

inline uint64_t fnv1a(const void* data, size_t n, uint64_t h = kFnvOffset) {
    auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= kFnvPrime; }
    return h;
}

class EventLog {
public:
    void append(LogEvent e) {
        e.seq = events_.size();
        hash_ = fnv1a(&e, sizeof e, hash_);
        events_.push_back(e);
    }
    const std::vector<LogEvent>& events() const { return events_; }
    size_t size() const { return events_.size(); }
    uint64_t hash() const { return hash_; }
    bool sameBytes(const EventLog& o) const {
        return events_.size() == o.events_.size() &&
               (events_.empty() || std::memcmp(events_.data(), o.events_.data(), events_.size() * sizeof(LogEvent)) == 0);
    }

private:
    std::vector<LogEvent> events_;
    uint64_t hash_ = kFnvOffset;
};

}  // namespace es
