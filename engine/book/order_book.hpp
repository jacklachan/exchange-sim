// One symbol's order book: price-time priority matching on hand-written structures.
//
//   bids_/asks_   red-black trees of PriceLevel (cached max bid / min ask = O(1) best price)
//   level->orders intrusive FIFO list per price (O(1) append and unlink-from-middle)
//   byId_         open-addressing hash map id -> Order* (O(1) cancel/modify lookup)
//   vis*/tot*     Fenwick trees over ticks: visible depth (FOK, sweep) and total depth (auction)
//   buy/sellStops binary heaps of pending stops (min-heap / max-heap on trigger price)
//   orders_/levels_ object pools (no malloc on the hot path)
//
// Semantics (order types, modify, icebergs, stops, auctions) are listed in docs/PROGRESS.md and
// are identical to reference/reference_book.hpp, which the differential test enforces.
// The price-level container is a template parameter (seam for phase 6 skip list / flat array):
// it must provide find/insert/erase/min/max/next/prev/size/checkProperties on its NodeType,
// and NodeType must derive from PriceLevel.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

#include "engine/book/order_types.hpp"
#include "engine/ds/fenwick.hpp"
#include "engine/ds/hash_map.hpp"
#include "engine/ds/heap.hpp"
#include "engine/ds/intrusive_list.hpp"
#include "engine/ds/object_pool.hpp"
#include "engine/ds/flat_levels.hpp"
#include "engine/ds/rb_tree.hpp"
#include "engine/ds/skip_list.hpp"
#include "engine/ds/trace.hpp"

namespace es {

struct PriceLevel;

struct Order {
    uint64_t id, account, seq;   // seq = priority stamp inside this book
    uint32_t symbol;
    int32_t priceTicks;          // limit price (0 for market / stop-market)
    int32_t stopTicks;           // trigger price for stops
    uint32_t qty;                // remaining quantity, hidden part included
    uint32_t visibleQty;         // what the book shows (< qty only for icebergs)
    uint32_t peak;               // iceberg slice size, 0 = plain order
    Side side; OrderType type; Tif tif;
    Order *prev, *next;          // intrusive FIFO links inside a price level
    PriceLevel* level;           // back-pointer for O(1) cancel; nullptr while not resting
    int32_t heapIdx;             // position in a stop heap, -1 if none
};

struct PriceLevel {
    int32_t priceTicks;
    uint64_t totalQty;           // visible quantity at this price
    IntrusiveList<Order> orders;
};

struct RbLevel : PriceLevel {    // a price level that is also a red-black tree node
    RbLevel *left, *right, *parent;
    bool red;
};
struct SkipLevel : PriceLevel {  // ... or a skip-list node
    SkipLevel* fwd[kSkipMaxLevel];
    SkipLevel* back;
    int height;
};
struct FlatLevel : PriceLevel {};  // ... or a slot of the flat array

struct AuctionResult {
    int32_t price = 0;           // 0 when nothing crosses
    uint64_t volume = 0, imbalance = 0;
};

template <class Levels = RbTree<RbLevel>, class Trace = NoTrace>
class OrderBookT {
public:
    using Node = typename Levels::NodeType;

    OrderBookT(int32_t maxTicks, BookListener* listener)
        : maxTicks_(maxTicks), l_(listener ? listener : &nullListener_),
          visBid_(maxTicks), visAsk_(maxTicks), totBid_(maxTicks), totAsk_(maxTicks) {}
    OrderBookT(const OrderBookT&) = delete;
    OrderBookT& operator=(const OrderBookT&) = delete;

    // ---- commands -------------------------------------------------------------------------
    void submit(const OrderSpec& s) {
        ES_ASSERT(s.qty > 0 && !byId_.find(s.id));
        if (auction_ && (s.type == OrderType::Market || s.tif != Tif::Gtc)) {
            emit(EvKind::Rejected, s.side, Reason::NotImmediateInAuction, s.id, s.price, s.qty);
            return;
        }
        Order* o = orders_.alloc();
        *o = Order{s.id, s.account, ++seq_, 0, s.price, s.stopPrice, s.qty, 0, s.peak,
                   s.side, s.type, s.tif, nullptr, nullptr, nullptr, -1};
        if (s.type == OrderType::Stop || s.type == OrderType::StopLimit) {
            byId_.insert(o->id, o);
            stops(o->side).push(o);
            emit(EvKind::StopPending, o->side, Reason::None, o->id, o->stopTicks, o->qty);
        } else {
            process(o);
        }
        runStops();
    }

    bool cancel(uint64_t id) {
        Order** p = byId_.find(id);
        if (!p) { emit(EvKind::Rejected, Side::None, Reason::UnknownOrder, id, 0, 0); return false; }
        Order* o = *p;
        if (o->level) removeResting(o);
        else stops(o->side).remove(o);
        byId_.erase(id);
        emit(EvKind::Done, o->side, Reason::Cancelled, id, o->priceTicks, o->qty);
        orders_.free(o);
        return true;
    }

    // qty = new remaining quantity. Same price and qty not increased keeps priority; anything
    // else is cancel/replace with a new seq (and may match).
    bool modify(uint64_t id, int32_t price, uint32_t qty) {
        ES_ASSERT(qty > 0);
        Order** p = byId_.find(id);
        if (!p) { emit(EvKind::Rejected, Side::None, Reason::UnknownOrder, id, 0, 0); return false; }
        Order* o = *p;
        if (!o->level) { emit(EvKind::Rejected, Side::None, Reason::StopNotModifiable, id, 0, 0); return false; }
        if (price == o->priceTicks && qty <= o->qty) {
            Node* L = static_cast<Node*>(o->level);
            uint32_t newVis = std::min(o->visibleQty, qty);
            uint32_t dVis = o->visibleQty - newVis, dQty = o->qty - qty;
            o->visibleQty = newVis;
            o->qty = qty;
            L->totalQty -= dVis;
            addVisible(o->side, price, -(int64_t)dVis);
            tot(o->side).add(price, -(int64_t)dQty);
            emit(EvKind::Modified, o->side, Reason::None, id, price, qty);
            return true;
        }
        removeResting(o);
        byId_.erase(id);
        o->priceTicks = price;
        o->qty = qty;
        o->seq = ++seq_;
        emit(EvKind::Modified, o->side, Reason::None, id, price, qty);
        process(o);
        runStops();
        return true;
    }

    // Call auction: orders collect without matching until uncross().
    void beginAuction() { auction_ = true; haltRequested_ = false; }

    // The exchange calls this from a trade callback when a circuit breaker trips: the current
    // event finishes, but no further stops trigger; the exchange then calls beginAuction().
    void requestHalt() { haltRequested_ = true; }

    // Price that maximises executed volume; ties -> min imbalance -> lowest price.
    // Each candidate costs two Fenwick queries: O(K log P).
    AuctionResult indicativeUncross() const {
        AuctionResult best;
        Node* bb = bids_.max();
        Node* ba = asks_.min();
        if (!bb || !ba || bb->priceTicks < ba->priceTicks) return best;
        auto consider = [&](int32_t p) {
            uint64_t d = (uint64_t)totBid_.suffix(p), s = (uint64_t)totAsk_.prefix(p);
            uint64_t v = std::min(d, s), imb = d > s ? d - s : s - d;
            if (v == 0) return;
            if (v > best.volume || (v == best.volume && (imb < best.imbalance || (imb == best.imbalance && p < best.price))))
                best = {p, v, imb};
        };
        // Only prices inside [best ask, best bid] can have non-zero volume.
        for (Node* L = bb; L && L->priceTicks >= ba->priceTicks; L = bids_.prev(L)) consider(L->priceTicks);
        for (Node* L = ba; L && L->priceTicks <= bb->priceTicks; L = asks_.next(L)) consider(L->priceTicks);
        return best;
    }

    void uncross() {
        AuctionResult r = indicativeUncross();
        auction_ = false;
        emit(EvKind::Uncross, Side::None, Reason::None, 0, r.price, (uint32_t)r.volume);
        for (uint64_t rem = r.volume; rem > 0;) {
            Order* b = bids_.max()->orders.front();
            Order* a = asks_.min()->orders.front();
            ES_ASSERT(b->priceTicks >= r.price && a->priceTicks <= r.price);
            uint32_t f = (uint32_t)std::min<uint64_t>({b->visibleQty, a->visibleQty, rem});
            trade(b->id, a->id, r.price, f, Side::None);
            rem -= f;
            fillResting(b, f);
            fillResting(a, f);
        }
        runStops();
    }

    // ---- queries --------------------------------------------------------------------------
    // Tag every traced structure with this symbol (RecordingTrace builds; no-op otherwise).
    void setTraceSymbol(uint32_t sym) {
        if constexpr (Trace::enabled) {
            auto tag = [sym](auto& t, TraceStruct st) { t.symbol = (uint16_t)sym; t.structure = (uint8_t)st; };
            tag(visBid_.tracer(), TraceStruct::BidVisible);
            tag(visAsk_.tracer(), TraceStruct::AskVisible);
            tag(totBid_.tracer(), TraceStruct::BidTotal);
            tag(totAsk_.tracer(), TraceStruct::AskTotal);
            tag(buyStops_.tracer(), TraceStruct::BuyStops);
            tag(sellStops_.tracer(), TraceStruct::SellStops);
            if constexpr (requires { bids_.tracer().structure; }) {
                tag(bids_.tracer(), TraceStruct::BidTree);
                tag(asks_.tracer(), TraceStruct::AskTree);
            }
        } else {
            (void)sym;
        }
    }

    int32_t maxTicks() const { return maxTicks_; }
    bool inAuction() const { return auction_; }
    bool hasLastPrice() const { return hasLast_; }
    int32_t lastPrice() const { return last_; }
    int32_t bestBid() const { return bids_.max() ? bids_.max()->priceTicks : 0; }
    int32_t bestAsk() const { return asks_.min() ? asks_.min()->priceTicks : 0; }
    const Order* find(uint64_t id) const { auto p = byId_.find(id); return p ? *p : nullptr; }
    const Levels& levels(Side s) const { return s == Side::Buy ? bids_ : asks_; }
    const Fenwick<Trace>& visibleDepth(Side s) const { return s == Side::Buy ? visBid_ : visAsk_; }
    const Fenwick<Trace>& totalDepth(Side s) const { return s == Side::Buy ? totBid_ : totAsk_; }
    size_t orderCount() const { return byId_.size(); }  // resting + pending stops
    size_t stopCount() const { return buyStops_.size() + sellStops_.size(); }
    template <class F> void forEachStop(F&& f) const {
        for (size_t i = 0; i < buyStops_.size(); ++i) f(*buyStops_.at(i));
        for (size_t i = 0; i < sellStops_.size(); ++i) f(*sellStops_.at(i));
    }

    // Worst price a market buy of qty would pay: Fenwick descent to the first tick where visible
    // ask depth reaches qty (hidden iceberg size only lowers the real cost); if the book is too
    // thin, the highest ask. 0 if there are no asks. Used for margin reservation.
    int32_t buySweepPrice(uint32_t qty) const {
        int t = visAsk_.lowerBound(qty);
        if (t <= maxTicks_) return t;
        return asks_.max() ? asks_.max()->priceTicks : 0;
    }

    // Section 8 invariants. Returns nullptr when all hold, else a description. O(P + N).
    const char* checkInvariants() const {
        if (!bids_.checkProperties() || !asks_.checkProperties()) return "red-black properties";
        if (!auction_ && bids_.max() && asks_.min() && bids_.max()->priceTicks >= asks_.min()->priceTicks)
            return "book crossed outside an auction";
        std::vector<int64_t> pv[2] = {std::vector<int64_t>(maxTicks_ + 1), std::vector<int64_t>(maxTicks_ + 1)};
        std::vector<int64_t> pt[2] = {pv[0], pv[1]};
        size_t resting = 0;
        for (int s = 0; s < 2; ++s) {
            const Levels& t = s == 0 ? bids_ : asks_;
            for (Node* L = t.min(); L; L = t.next(L)) {
                if (L->orders.empty()) return "empty price level left in tree";
                uint64_t sum = 0, prevSeq = 0;
                size_t cnt = 0;
                for (const Order* o = L->orders.front(); o; o = o->next) {
                    if (o->level != L || (int)o->side != s || o->priceTicks != L->priceTicks) return "order/level link";
                    if (o->seq <= prevSeq) return "FIFO seq not increasing within level";
                    if (o->visibleQty == 0 || o->visibleQty > o->qty || (o->peak == 0 && o->visibleQty != o->qty) ||
                        (o->peak != 0 && o->visibleQty > o->peak))
                        return "visible quantity";
                    const Order* const* m = byId_.find(o->id);
                    if (!m || *m != o) return "resting order missing from hash map";
                    prevSeq = o->seq;
                    sum += o->visibleQty;
                    pv[s][o->priceTicks] += o->visibleQty;
                    pt[s][o->priceTicks] += o->qty;
                    ++resting;
                    ++cnt;
                }
                if (cnt != L->orders.size()) return "list size";
                if (sum != L->totalQty) return "level total != sum of visible qty";
            }
        }
        if (Fenwick<Trace>::build(pv[0]) != visBid_.raw() || Fenwick<Trace>::build(pv[1]) != visAsk_.raw())
            return "visible Fenwick != visible qty per tick";
        if (Fenwick<Trace>::build(pt[0]) != totBid_.raw() || Fenwick<Trace>::build(pt[1]) != totAsk_.raw())
            return "total Fenwick != qty per tick";
        if (!buyStops_.check() || !sellStops_.check()) return "stop heap property";
        const char* bad = nullptr;
        forEachStop([&](const Order& o) {
            const Order* const* m = byId_.find(o.id);
            if (!m || *m != &o || o.level || (o.type != OrderType::Stop && o.type != OrderType::StopLimit)) bad = "stop entry";
        });
        if (bad) return bad;
        if (byId_.size() != resting + stopCount()) return "hash map size != resting + pending orders";
        if (orders_.live() != byId_.size()) return "order pool leak";
        if (levels_.live() != bids_.size() + asks_.size()) return "level pool leak";
        return nullptr;
    }

private:
    struct BuyStopFirst {   // min-heap: lowest trigger first
        bool operator()(const Order* a, const Order* b) const {
            return a->stopTicks != b->stopTicks ? a->stopTicks < b->stopTicks : a->seq < b->seq;
        }
    };
    struct SellStopFirst {  // max-heap: highest trigger first
        bool operator()(const Order* a, const Order* b) const {
            return a->stopTicks != b->stopTicks ? a->stopTicks > b->stopTicks : a->seq < b->seq;
        }
    };
    using BuyHeap = PtrHeap<Order, BuyStopFirst, Trace>;
    using SellHeap = PtrHeap<Order, SellStopFirst, Trace>;

    void emit(EvKind k, Side s, Reason r, uint64_t id, int32_t px, uint32_t q, uint64_t other = 0) {
        l_->onEvent(BookEvent{k, s, r, id, other, px, q});
    }

    Levels& side(Side s) { return s == Side::Buy ? bids_ : asks_; }
    Fenwick<Trace>& vis(Side s) { return s == Side::Buy ? visBid_ : visAsk_; }
    // Every change of visible depth goes through here, so listeners (time travel) see them all.
    void addVisible(Side s, int32_t px, int64_t d) {
        vis(s).add(px, d);
        l_->onDepth(s, px, d);
    }
    Fenwick<Trace>& tot(Side s) { return s == Side::Buy ? totBid_ : totAsk_; }
    struct StopHeapRef {    // tiny adaptor so push/remove read the same for both heaps
        BuyHeap* b; SellHeap* s;
        void push(Order* o) { b ? b->push(o) : s->push(o); }
        void remove(Order* o) { b ? b->remove(o) : s->remove(o); }
    };
    StopHeapRef stops(Side s) { return s == Side::Buy ? StopHeapRef{&buyStops_, nullptr} : StopHeapRef{nullptr, &sellStops_}; }

    void trade(uint64_t buyId, uint64_t sellId, int32_t px, uint32_t q, Side aggressor) {
        last_ = px;
        hasLast_ = true;
        emit(EvKind::Trade, aggressor, Reason::None, buyId, px, q, sellId);
    }

    // FOK pre-check in O(log P): visible quantity at acceptable prices on the other side.
    uint64_t fokAvailable(const Order* o) const {
        if (o->side == Side::Buy)
            return (uint64_t)(o->type == OrderType::Market ? visAsk_.total() : visAsk_.prefix(o->priceTicks));
        return (uint64_t)(o->type == OrderType::Market ? visBid_.total() : visBid_.suffix(o->priceTicks));
    }

    // Incoming (or re-entering) order: FOK check, match, then rest / expire / done.
    void process(Order* o) {
        if (o->tif == Tif::Fok && !auction_ && fokAvailable(o) < o->qty) {
            emit(EvKind::Rejected, o->side, Reason::FokUnfillable, o->id, o->priceTicks, o->qty);
            orders_.free(o);
            return;
        }
        if (!auction_) match(o);
        if (o->qty == 0) {
            emit(EvKind::Done, o->side, Reason::Filled, o->id, o->priceTicks, 0);
            orders_.free(o);
        } else if (o->type == OrderType::Market || o->tif != Tif::Gtc) {
            emit(EvKind::Done, o->side, Reason::Expired, o->id, o->priceTicks, o->qty);
            orders_.free(o);
        } else {
            rest(o);
            emit(EvKind::Rested, o->side, Reason::None, o->id, o->priceTicks, o->qty);
        }
    }

    void match(Order* o) {
        bool buy = o->side == Side::Buy;
        while (o->qty > 0) {
            Node* L = buy ? asks_.min() : bids_.max();
            if (!L) break;
            if (o->type != OrderType::Market && (buy ? L->priceTicks > o->priceTicks : L->priceTicks < o->priceTicks)) break;
            Order* r = L->orders.front();
            uint32_t f = std::min(o->qty, r->visibleQty);
            if (buy) trade(o->id, r->id, L->priceTicks, f, Side::Buy);
            else trade(r->id, o->id, L->priceTicks, f, Side::Sell);
            o->qty -= f;
            fillResting(r, f);
        }
    }

    // A resting order trades f. It is removed when empty; an iceberg whose slice is used up
    // refills and goes to the back of the level (it loses time priority).
    void fillResting(Order* r, uint32_t f) {
        Node* L = static_cast<Node*>(r->level);
        int32_t px = L->priceTicks;
        r->qty -= f;
        r->visibleQty -= f;
        L->totalQty -= f;
        addVisible(r->side, px, -(int64_t)f);
        tot(r->side).add(px, -(int64_t)f);
        if (r->qty == 0) {
            L->orders.remove(r);
            byId_.erase(r->id);
            emit(EvKind::Done, r->side, Reason::Filled, r->id, px, 0);
            Side s = r->side;
            orders_.free(r);
            if (L->orders.empty()) eraseLevel(L, s);
        } else if (r->visibleQty == 0) {
            r->visibleQty = std::min(r->peak, r->qty);
            r->seq = ++seq_;
            L->orders.remove(r);
            L->orders.pushBack(r);
            L->totalQty += r->visibleQty;
            addVisible(r->side, px, r->visibleQty);
            emit(EvKind::Refill, r->side, Reason::None, r->id, px, r->visibleQty);
        }
    }

    void rest(Order* o) {
        o->visibleQty = o->peak ? std::min(o->peak, o->qty) : o->qty;
        Levels& t = side(o->side);
        Node* L = t.find(o->priceTicks);
        if (!L) {
            L = levels_.alloc();
            L->priceTicks = o->priceTicks;
            t.insert(L);
        }
        L->orders.pushBack(o);
        o->level = L;
        L->totalQty += o->visibleQty;
        addVisible(o->side, o->priceTicks, o->visibleQty);
        tot(o->side).add(o->priceTicks, o->qty);
        byId_.insert(o->id, o);
    }

    void removeResting(Order* o) {
        Node* L = static_cast<Node*>(o->level);
        L->orders.remove(o);
        L->totalQty -= o->visibleQty;
        addVisible(o->side, o->priceTicks, -(int64_t)o->visibleQty);
        tot(o->side).add(o->priceTicks, -(int64_t)o->qty);
        o->level = nullptr;
        if (L->orders.empty()) eraseLevel(L, o->side);
    }

    void eraseLevel(Node* L, Side s) {
        side(s).erase(L);
        levels_.free(L);
    }

    // After trades: trigger buy stops with stop <= last and sell stops with stop >= last, inject
    // them in seq order, and repeat until no heap top qualifies (a cascade).
    void runStops() {
        while (hasLast_ && !auction_ && !haltRequested_) {
            batch_.clear();
            while (!buyStops_.empty() && buyStops_.top()->stopTicks <= last_) batch_.push_back(buyStops_.pop());
            while (!sellStops_.empty() && sellStops_.top()->stopTicks >= last_) batch_.push_back(sellStops_.pop());
            if (batch_.empty()) return;
            std::sort(batch_.begin(), batch_.end(), [](const Order* a, const Order* b) { return a->seq < b->seq; });
            for (Order* o : batch_) {
                if (haltRequested_) { stops(o->side).push(o); continue; }  // halted mid-cascade: keep waiting
                byId_.erase(o->id);
                o->type = o->type == OrderType::Stop ? OrderType::Market : OrderType::Limit;
                Reason r = l_->onTrigger(o->id, o->side, o->type, o->qty);
                if (r != Reason::None) {
                    emit(EvKind::Rejected, o->side, r, o->id, o->priceTicks, o->qty);
                    orders_.free(o);
                    continue;
                }
                emit(EvKind::Triggered, o->side, Reason::None, o->id, o->stopTicks, o->qty);
                o->seq = ++seq_;
                process(o);
            }
        }
    }

    int32_t maxTicks_;
    BookListener nullListener_;
    BookListener* l_;
    Levels bids_, asks_;
    ObjectPool<Order> orders_;
    ObjectPool<Node> levels_;
    HashMap<Order*> byId_;
    Fenwick<Trace> visBid_, visAsk_, totBid_, totAsk_;
    BuyHeap buyStops_;
    SellHeap sellStops_;
    std::vector<Order*> batch_;
    uint64_t seq_ = 0;
    int32_t last_ = 0;
    bool hasLast_ = false, auction_ = false, haltRequested_ = false;
};

// Compile-time choices for the default book (used by the Exchange):
//   ES_LEVELS_SKIPLIST / ES_LEVELS_FLAT swap the price-level container (test builds
//   es_tests_skiplist / es_tests_flat run the differential tests with them);
//   ES_TRACE turns on structure tracing (RecordingTrace) for the inspector build.
#if defined(ES_TRACE)
using BookTrace = RecordingTrace;
#else
using BookTrace = NoTrace;
#endif
#if defined(ES_LEVELS_SKIPLIST)
using DefaultLevels = SkipList<SkipLevel>;
#elif defined(ES_LEVELS_FLAT)
using DefaultLevels = FlatLevels<FlatLevel>;
#else
using DefaultLevels = RbTree<RbLevel, BookTrace>;
#endif
using OrderBook = OrderBookT<DefaultLevels, BookTrace>;

}  // namespace es
