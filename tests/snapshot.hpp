// Book snapshots in one common format so engine and reference states can be compared.
#pragma once
#include <algorithm>
#include <vector>

#include "engine/book/order_book.hpp"
#include "reference/reference_book.hpp"

namespace th {
using namespace es;

struct SnapOrder {
    uint64_t id, seq;
    int32_t price, stop;
    uint32_t qty, visible;
    Side side;
    bool operator==(const SnapOrder&) const = default;
};

struct Snapshot {
    std::vector<SnapOrder> bids, asks;  // priority order, best first
    std::vector<SnapOrder> stops;       // sorted by id
    bool operator==(const Snapshot&) const = default;
};

inline Snapshot snapshot(const ref::ReferenceBook& b) {
    Snapshot s;
    auto conv = [](const ref::RefOrder& o) { return SnapOrder{o.id, o.seq, o.price, o.stop, o.qty, o.visible, o.side}; };
    for (auto& o : b.bids) s.bids.push_back(conv(o));
    for (auto& o : b.asks) s.asks.push_back(conv(o));
    for (auto& o : b.stops) { auto c = conv(o); c.visible = 0; s.stops.push_back(c); }
    std::sort(s.stops.begin(), s.stops.end(), [](auto& a, auto& b) { return a.id < b.id; });
    return s;
}

template <class L, class T>
Snapshot snapshot(const OrderBookT<L, T>& b) {
    Snapshot s;
    auto conv = [](const Order& o) { return SnapOrder{o.id, o.seq, o.priceTicks, o.stopTicks, o.qty, o.visibleQty, o.side}; };
    const L& bids = b.levels(Side::Buy);
    for (auto* lv = bids.max(); lv; lv = bids.prev(lv))
        for (const Order* o = lv->orders.front(); o; o = o->next) s.bids.push_back(conv(*o));
    const L& asks = b.levels(Side::Sell);
    for (auto* lv = asks.min(); lv; lv = asks.next(lv))
        for (const Order* o = lv->orders.front(); o; o = o->next) s.asks.push_back(conv(*o));
    b.forEachStop([&](const Order& o) { auto c = conv(o); c.visible = 0; s.stops.push_back(c); });
    std::sort(s.stops.begin(), s.stops.end(), [](auto& a, auto& b) { return a.id < b.id; });
    return s;
}

}  // namespace th
