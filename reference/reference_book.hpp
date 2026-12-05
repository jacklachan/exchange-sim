// Brute-force reference book: obviously correct, deliberately slow.
// Each side is one std::vector kept in priority order (best price first, then lowest seq), so
// "best" is element 0 and every operation is a linear scan. Stops are an unsorted vector.
// It implements exactly the semantics documented in docs/PROGRESS.md ("Book semantics"), and
// the engine's OrderBook is checked against it event by event in the differential test.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

#include "engine/book/order_types.hpp"

namespace ref {

using namespace es;

struct RefOrder {
    uint64_t id = 0, account = 0, seq = 0;
    Side side = Side::Buy;
    OrderType type = OrderType::Limit;
    Tif tif = Tif::Gtc;
    int32_t price = 0, stop = 0;
    uint32_t qty = 0, visible = 0, peak = 0;
};

class ReferenceBook {
public:
    // maxTicks is unused (no Fenwick here); kept so both books construct the same way.
    ReferenceBook(int32_t /*maxTicks*/, BookListener* l) : l_(l) {}

    std::vector<RefOrder> bids, asks, stops;  // public: tests read them directly

    bool inAuction() const { return auction_; }
    bool hasLastPrice() const { return hasLast_; }
    int32_t lastPrice() const { return last_; }

    void submit(const OrderSpec& s) {
        if (auction_ && (s.type == OrderType::Market || s.tif != Tif::Gtc)) {
            emit({EvKind::Rejected, s.side, Reason::NotImmediateInAuction, s.id, 0, s.price, s.qty});
            return;
        }
        RefOrder o{s.id, s.account, ++seq_, s.side, s.type, s.tif, s.price, s.stopPrice, s.qty, 0, s.peak};
        if (s.type == OrderType::Stop || s.type == OrderType::StopLimit) {
            stops.push_back(o);
            emit({EvKind::StopPending, o.side, Reason::None, o.id, 0, o.stop, o.qty});
        } else {
            process(o);
        }
        runStops();
    }

    bool cancel(uint64_t id) {
        for (auto* v : {&bids, &asks, &stops})
            for (size_t i = 0; i < v->size(); ++i)
                if ((*v)[i].id == id) {
                    RefOrder o = (*v)[i];
                    v->erase(v->begin() + i);
                    emit({EvKind::Done, o.side, Reason::Cancelled, o.id, 0, o.price, o.qty});
                    return true;
                }
        emit({EvKind::Rejected, Side::None, Reason::UnknownOrder, id, 0, 0, 0});
        return false;
    }

    // Modify rules: same price and qty not increased => keep priority (qty-down in place);
    // otherwise cancel/replace: new seq, may match like a fresh limit order.
    bool modify(uint64_t id, int32_t price, uint32_t qty) {
        for (auto* v : {&bids, &asks})
            for (size_t i = 0; i < v->size(); ++i) {
                RefOrder& o = (*v)[i];
                if (o.id != id) continue;
                if (price == o.price && qty <= o.qty) {
                    o.visible = std::min(o.visible, qty);
                    o.qty = qty;
                    emit({EvKind::Modified, o.side, Reason::None, id, 0, price, qty});
                    return true;
                }
                RefOrder c = o;
                v->erase(v->begin() + i);
                c.price = price;
                c.qty = qty;
                c.seq = ++seq_;
                emit({EvKind::Modified, c.side, Reason::None, id, 0, price, qty});
                process(c);
                runStops();
                return true;
            }
        bool isStop = std::any_of(stops.begin(), stops.end(), [&](const RefOrder& o) { return o.id == id; });
        emit({EvKind::Rejected, Side::None, isStop ? Reason::StopNotModifiable : Reason::UnknownOrder, id, 0, 0, 0});
        return false;
    }

    void beginAuction() { auction_ = true; }

    // Clearing price: max executable volume, then min |imbalance|, then lowest price.
    // Demand/supply count total quantity (hidden iceberg size included).
    void uncross() {
        int32_t bestP = 0;
        uint64_t bestV = 0, bestImb = 0;
        std::vector<int32_t> candidates;
        for (auto& o : bids) candidates.push_back(o.price);
        for (auto& o : asks) candidates.push_back(o.price);
        for (int32_t p : candidates) {
            uint64_t d = 0, s = 0;
            for (auto& o : bids) if (o.price >= p) d += o.qty;
            for (auto& o : asks) if (o.price <= p) s += o.qty;
            uint64_t v = std::min(d, s), imb = d > s ? d - s : s - d;
            if (v == 0) continue;
            if (v > bestV || (v == bestV && (imb < bestImb || (imb == bestImb && p < bestP)))) {
                bestP = p; bestV = v; bestImb = imb;
            }
        }
        auction_ = false;
        emit({EvKind::Uncross, Side::None, Reason::None, 0, 0, bestP, (uint32_t)bestV});
        uint64_t rem = bestV;
        while (rem > 0) {
            uint32_t f = (uint32_t)std::min<uint64_t>({bids[0].visible, asks[0].visible, rem});
            trade(bids[0].id, asks[0].id, bestP, f, Side::None);
            rem -= f;
            fillResting(bids, f);
            fillResting(asks, f);
        }
        runStops();
    }

private:
    void emit(const BookEvent& e) { if (l_) l_->onEvent(e); }

    // a before b in queue priority?
    static bool before(const RefOrder& a, const RefOrder& b) {
        if (a.price != b.price) return a.side == Side::Buy ? a.price > b.price : a.price < b.price;
        return a.seq < b.seq;
    }
    void insertSorted(const RefOrder& o) {
        auto& v = o.side == Side::Buy ? bids : asks;
        size_t i = 0;
        while (i < v.size() && before(v[i], o)) ++i;
        v.insert(v.begin() + i, o);
    }

    void trade(uint64_t buyId, uint64_t sellId, int32_t px, uint32_t q, Side aggressor) {
        last_ = px;
        hasLast_ = true;
        emit({EvKind::Trade, aggressor, Reason::None, buyId, sellId, px, q});
    }

    // Fill f from the best resting order of side v (element 0).
    void fillResting(std::vector<RefOrder>& v, uint32_t f) {
        RefOrder& r = v[0];
        r.qty -= f;
        r.visible -= f;
        if (r.qty == 0) {
            RefOrder c = r;
            v.erase(v.begin());
            emit({EvKind::Done, c.side, Reason::Filled, c.id, 0, c.price, 0});
        } else if (r.visible == 0) {  // iceberg: refill and go to the back of the price level
            RefOrder c = r;
            v.erase(v.begin());
            c.visible = std::min(c.peak, c.qty);
            c.seq = ++seq_;
            insertSorted(c);
            emit({EvKind::Refill, c.side, Reason::None, c.id, 0, c.price, c.visible});
        }
    }

    uint64_t fokAvailable(const RefOrder& o) const {
        uint64_t sum = 0;
        for (auto& r : o.side == Side::Buy ? asks : bids)
            if (o.type == OrderType::Market || (o.side == Side::Buy ? r.price <= o.price : r.price >= o.price))
                sum += r.visible;  // visible only: FOK cannot see hidden iceberg size
        return sum;
    }

    void process(RefOrder o) {
        if (o.tif == Tif::Fok && !auction_ && fokAvailable(o) < o.qty) {
            emit({EvKind::Rejected, o.side, Reason::FokUnfillable, o.id, 0, o.price, o.qty});
            return;
        }
        if (!auction_) {
            auto& opp = o.side == Side::Buy ? asks : bids;
            while (o.qty > 0 && !opp.empty()) {
                const RefOrder& r = opp[0];
                if (o.type != OrderType::Market && (o.side == Side::Buy ? r.price > o.price : r.price < o.price)) break;
                uint32_t f = std::min(o.qty, r.visible);
                if (o.side == Side::Buy) trade(o.id, r.id, r.price, f, o.side);
                else trade(r.id, o.id, r.price, f, o.side);
                o.qty -= f;
                fillResting(opp, f);
            }
        }
        if (o.qty == 0) {
            emit({EvKind::Done, o.side, Reason::Filled, o.id, 0, o.price, 0});
        } else if (o.type == OrderType::Market || o.tif != Tif::Gtc) {
            emit({EvKind::Done, o.side, Reason::Expired, o.id, 0, o.price, o.qty});
        } else {
            o.visible = o.peak ? std::min(o.peak, o.qty) : o.qty;
            insertSorted(o);
            emit({EvKind::Rested, o.side, Reason::None, o.id, 0, o.price, o.qty});
        }
    }

    // After trades: trigger every buy-stop with stop <= last and sell-stop with stop >= last,
    // inject them in seq order, repeat until nothing qualifies (cascades).
    void runStops() {
        while (hasLast_ && !auction_) {
            std::vector<RefOrder> batch;
            for (size_t i = 0; i < stops.size();) {
                const RefOrder& s = stops[i];
                if (s.side == Side::Buy ? s.stop <= last_ : s.stop >= last_) {
                    batch.push_back(s);
                    stops.erase(stops.begin() + i);
                } else {
                    ++i;
                }
            }
            if (batch.empty()) break;
            std::sort(batch.begin(), batch.end(), [](auto& a, auto& b) { return a.seq < b.seq; });
            for (RefOrder o : batch) {
                o.type = o.type == OrderType::Stop ? OrderType::Market : OrderType::Limit;
                Reason r = l_ ? l_->onTrigger(o.id, o.side, o.type, o.qty) : Reason::None;
                if (r != Reason::None) {
                    emit({EvKind::Rejected, o.side, r, o.id, 0, o.price, o.qty});
                    continue;
                }
                emit({EvKind::Triggered, o.side, Reason::None, o.id, 0, o.stop, o.qty});
                o.seq = ++seq_;
                process(o);
            }
        }
    }

    BookListener* l_;
    uint64_t seq_ = 0;
    int32_t last_ = 0;
    bool hasLast_ = false, auction_ = false;
};

}  // namespace ref
