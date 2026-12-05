// Shared test helpers: event recorder, order-spec builders, event printing.
#pragma once
#include <cstdio>
#include <string>
#include <vector>

#include "engine/book/order_types.hpp"

namespace th {
using namespace es;

struct Recorder : BookListener {
    std::vector<BookEvent> ev;
    void onEvent(const BookEvent& e) override { ev.push_back(e); }
    std::vector<BookEvent> take() { auto v = std::move(ev); ev.clear(); return v; }
};

inline OrderSpec limit(uint64_t id, Side s, int32_t px, uint32_t q, Tif tif = Tif::Gtc, uint32_t peak = 0) {
    OrderSpec o; o.id = id; o.side = s; o.price = px; o.qty = q; o.tif = tif; o.peak = peak; return o;
}
inline OrderSpec market(uint64_t id, Side s, uint32_t q, Tif tif = Tif::Gtc) {
    OrderSpec o; o.id = id; o.side = s; o.type = OrderType::Market; o.qty = q; o.tif = tif; return o;
}
inline OrderSpec stop(uint64_t id, Side s, int32_t trigger, uint32_t q) {
    OrderSpec o; o.id = id; o.side = s; o.type = OrderType::Stop; o.stopPrice = trigger; o.qty = q; return o;
}
inline OrderSpec stopLimit(uint64_t id, Side s, int32_t trigger, int32_t px, uint32_t q) {
    OrderSpec o = stop(id, s, trigger, q); o.type = OrderType::StopLimit; o.price = px; return o;
}

inline BookEvent trade(uint64_t buy, uint64_t sell, int32_t px, uint32_t q, Side aggr) {
    return {EvKind::Trade, aggr, Reason::None, buy, sell, px, q};
}
inline BookEvent done(uint64_t id, Side s, Reason r, int32_t px, uint32_t rem = 0) {
    return {EvKind::Done, s, r, id, 0, px, rem};
}
inline BookEvent rested(uint64_t id, Side s, int32_t px, uint32_t q) {
    return {EvKind::Rested, s, Reason::None, id, 0, px, q};
}

inline std::string str(const BookEvent& e) {
    char b[160];
    std::snprintf(b, sizeof b, "{kind=%d side=%d reason=%d id=%llu other=%llu px=%d qty=%u}", (int)e.kind, (int)e.side,
                  (int)e.reason, (unsigned long long)e.id, (unsigned long long)e.otherId, e.price, e.qty);
    return b;
}
inline void dump(const char* label, const std::vector<BookEvent>& v) {
    std::printf("    %s (%zu events)\n", label, v.size());
    for (auto& e : v) std::printf("      %s\n", str(e).c_str());
}

}  // namespace th
