// Gate 6 oracle tests: each phase-6 structure vs an obviously-correct brute-force version,
// at least 1,000,000 random operations each. Plus the structure-trace recording test.
#include <algorithm>
#include <set>
#include <utility>
#include <vector>

#include "engine/book/order_book.hpp"
#include "engine/ds/indexed_heap.hpp"
#include "engine/ds/order_stat_tree.hpp"
#include "engine/ds/persistent_segtree.hpp"
#include "engine/ds/segment_tree.hpp"
#include "engine/sim/rng.hpp"
#include "tests/framework/test.hpp"
#include "tests/helpers.hpp"

using namespace es;

constexpr int kOps6 = 1'000'000;

TEST_CASE("oracle: segment tree over candles vs linear merge (1M ops)") {
    SegmentTree<Candle> st;
    std::vector<Candle> brute;
    Rng rng(61);
    int bad = 0;
    for (int op = 0; op < kOps6; ++op) {
        if (rng.chance(50)) {
            size_t i = rng.below(rng.chance(98) ? std::max<size_t>(brute.size(), 1) : 600);  // sometimes grow
            Candle c;
            for (int t = (int)rng.below(4); t > 0; --t) c.addTrade((int32_t)rng.range(900, 1100), (uint32_t)rng.range(1, 500));
            if (rng.chance(5)) c.flags = (uint8_t)rng.range(1, 3);
            st.set(i, c);
            if (i >= brute.size()) brute.resize(i + 1);
            brute[i] = c;
        } else {
            size_t n = brute.size() + 3;
            size_t l = rng.below(n), r = rng.chance(10) ? l + rng.below(5) : rng.below(n);
            Candle want;
            for (size_t i = l; i <= r && i < brute.size(); ++i) want = Candle::merge(want, brute[i]);
            if (!(st.query(l, r) == want)) ++bad;
        }
        if (st.size() != brute.size()) ++bad;
    }
    CHECK_EQ(bad, 0);
    CHECK(brute.size() > 500);
}

TEST_CASE("segment tree: worked candle merge keeps open from the left and close from the right") {
    SegmentTree<Candle> st;
    Candle a, b, c;
    a.addTrade(100, 10); a.addTrade(104, 5);   // O100 H104 L100 C104
    c.addTrade(98, 7);                         // bucket 1 left empty (no trades)
    st.set(0, a); st.set(1, b); st.set(2, c);
    Candle q = st.query(0, 2);
    CHECK(q.open == 100 && q.high == 104 && q.low == 98 && q.close == 98 && q.volume == 22 && q.trades == 3);
}

namespace {
template <class Before>
void indexedHeapOracle(uint64_t seed, int ops) {
    constexpr size_t N = 64;
    IndexedHeap<int64_t, Before> h(N);
    std::vector<int64_t> key(N);
    std::vector<bool> in(N, false);
    Before before;
    auto best = [&](size_t a, size_t b) {  // true if item a ranks above item b
        if (before(key[a], key[b])) return true;
        if (before(key[b], key[a])) return false;
        return a < b;
    };
    Rng rng(seed);
    int bad = 0;
    for (int op = 0; op < ops; ++op) {
        size_t it = rng.below(N);
        uint32_t r = (uint32_t)rng.below(100);
        if (r < 55) {
            key[it] = rng.range(-50, 50);  // small range: lots of ties
            in[it] = true;
            h.set(it, key[it]);
        } else if (r < 75) {
            if (in[it]) { h.remove(it); in[it] = false; }
        } else if (r < 85) {
            if (!h.empty()) {
                size_t want = N;
                for (size_t i = 0; i < N; ++i) if (in[i] && (want == N || best(i, want))) want = i;
                if (h.pop() != want) ++bad;
                in[want] = false;
            }
        } else {
            std::vector<uint32_t> all;
            for (size_t i = 0; i < N; ++i) if (in[i]) all.push_back((uint32_t)i);
            std::sort(all.begin(), all.end(), [&](uint32_t a, uint32_t b) { return best(a, b); });
            size_t k = rng.below(8);
            all.resize(std::min(all.size(), k));
            if (h.topK(k) != all) ++bad;
        }
        size_t cnt = 0;
        for (bool b : in) cnt += b;
        if (h.size() != cnt || h.contains(it) != in[it]) ++bad;
        if (op % 1000 == 0 && !h.check()) ++bad;
    }
    CHECK_EQ(bad, 0);
    CHECK(h.check());
}
}  // namespace

TEST_CASE("oracle: indexed heap (min) vs linear scan (1M ops)") { indexedHeapOracle<std::less<int64_t>>(62, kOps6); }
TEST_CASE("oracle: indexed heap (max) vs linear scan (200k ops)") { indexedHeapOracle<std::greater<int64_t>>(63, 200'000); }

TEST_CASE("oracle: order-statistic tree vs sorted vector (1M ops)") {
    constexpr uint32_t N = 4096;
    OrderStatTree t;
    std::vector<std::pair<int64_t, uint32_t>> brute;  // (-score, id): ascending = rank order
    std::vector<int64_t> score(N);
    std::vector<bool> in(N, false);
    Rng rng(64);
    int bad = 0;
    for (int op = 0; op < kOps6; ++op) {
        uint32_t id = (uint32_t)rng.below(N);
        uint32_t r = (uint32_t)rng.below(100);
        if (r < 45) {
            if (in[id]) brute.erase(std::lower_bound(brute.begin(), brute.end(), std::make_pair(-score[id], id)));
            score[id] = rng.range(-2000, 2000);
            in[id] = true;
            t.set(id, score[id]);
            brute.insert(std::lower_bound(brute.begin(), brute.end(), std::make_pair(-score[id], id)), {-score[id], id});
        } else if (r < 60) {
            if (in[id]) {
                t.erase(id);
                brute.erase(std::lower_bound(brute.begin(), brute.end(), std::make_pair(-score[id], id)));
                in[id] = false;
            }
        } else if (r < 80) {
            if (in[id]) {
                size_t want = std::lower_bound(brute.begin(), brute.end(), std::make_pair(-score[id], id)) - brute.begin() + 1;
                if (t.rank(id) != want) ++bad;
            }
        } else if (!brute.empty()) {
            uint32_t k = (uint32_t)rng.range(1, (int64_t)brute.size());
            if (t.kth(k) != brute[k - 1].second) ++bad;
        }
        if (t.size() != brute.size() || t.contains(id) != in[id]) ++bad;
        if (op % 997 == 0 && !t.checkProperties()) ++bad;
    }
    CHECK_EQ(bad, 0);
    CHECK(t.checkProperties());
    CHECK(t.size() > 1000);
    CHECK(t.height() <= 2 * 13);  // red-black bound 2 log2(n+1)
}

TEST_CASE("oracle: persistent segment tree, queries on old versions vs replayed arrays (1M ops)") {
    constexpr int P = 256, kEvery = 512;  // a brute-force checkpoint every 512 versions
    PersistentSegTree t(P);
    std::vector<int32_t> roots{0};
    std::vector<std::pair<int, int64_t>> ops{{1, 0}};  // ops[v] = change that made version v
    std::vector<std::vector<int64_t>> checkpoints{std::vector<int64_t>(P + 1, 0)};
    std::vector<int64_t> cur(P + 1, 0);
    Rng rng(65);
    int bad = 0;
    auto stateAt = [&](size_t v) {
        std::vector<int64_t> a = checkpoints[v / kEvery];
        for (size_t i = v / kEvery * kEvery + 1; i <= v; ++i) a[ops[i].first] += ops[i].second;
        return a;
    };
    for (int op = 0; op < kOps6; ++op) {
        if (rng.chance(55)) {
            int tick = (int)rng.range(1, P);
            int64_t d = rng.chance(55) ? rng.range(1, 300) : -rng.range(0, cur[tick]);  // depth stays >= 0
            size_t before = t.nodeCount();
            roots.push_back(t.update(roots.back(), tick, d));
            if (t.nodeCount() - before != 9) ++bad;  // exactly one root-to-leaf path copied (log2 256 + 1)
            cur[tick] += d;
            ops.push_back({tick, d});
            if ((roots.size() - 1) % kEvery == 0) checkpoints.push_back(cur);
        } else {
            size_t v = rng.chance(50) ? roots.size() - 1 - rng.below(std::min<size_t>(roots.size(), 1000)) : rng.below(roots.size());
            std::vector<int64_t> a = stateAt(v);
            if (rng.chance(50)) {
                int tick = (int)rng.range(1, P);
                if (t.at(roots[v], tick) != a[tick]) ++bad;
                int64_t sum = 0;
                for (int i = 1; i <= P; ++i) sum += a[i];
                if (t.total(roots[v]) != sum) ++bad;
            } else {
                bool desc = rng.chance(50);
                size_t k = rng.range(1, 12);
                std::vector<std::pair<int32_t, int64_t>> got, want;
                t.levels(roots[v], desc, k, got);
                for (int i = 0; i < P && want.size() < k; ++i) {
                    int tick = desc ? P - i : i + 1;
                    if (a[tick]) want.push_back({tick, a[tick]});
                }
                if (got != want) ++bad;
            }
        }
    }
    CHECK_EQ(bad, 0);
    CHECK(roots.size() > 500'000);
}

namespace {
// Same oracle as the red-black tree's, for the alternative price-level containers.
template <class C>
void levelContainerOracle(uint64_t seed) {
    using Node = typename C::NodeType;
    constexpr int K = 4096;
    std::vector<Node> nodes(K);
    for (int i = 0; i < K; ++i) nodes[i].priceTicks = i;
    std::vector<bool> in(K, false);
    C t;
    std::set<int> o;
    Rng rng(seed);
    int bad = 0;
    for (int op = 0; op < kOps6; ++op) {
        int insertBias = ((op / 50000) % 2 == 0) ? 70 : 30;
        int k = (int)rng.below(K);
        if (!in[k] && rng.chance(insertBias)) { t.insert(&nodes[k]); o.insert(k); in[k] = true; }
        else if (in[k] && !rng.chance(insertBias)) { t.erase(&nodes[k]); o.erase(k); in[k] = false; }
        int q = (int)rng.below(K);
        Node* f = t.find(q);
        if ((f != nullptr) != (o.count(q) == 1) || (f && f->priceTicks != q)) ++bad;
        if (t.size() != o.size()) ++bad;
        if (!o.empty()) {
            if (!t.min() || t.min()->priceTicks != *o.begin() || !t.max() || t.max()->priceTicks != *o.rbegin()) ++bad;
            if (f) {
                auto it = o.find(q);
                auto nx = std::next(it);
                Node* n = t.next(f);
                if ((nx == o.end()) != (n == nullptr) || (n && n->priceTicks != *nx)) ++bad;
                Node* p = t.prev(f);
                if ((it == o.begin()) != (p == nullptr) || (p && p->priceTicks != *std::prev(it))) ++bad;
            }
        } else if (t.min() || t.max()) ++bad;
        if (op % 997 == 0 && !t.checkProperties()) ++bad;
    }
    CHECK_EQ(bad, 0);
    CHECK(t.checkProperties());
}
}  // namespace

TEST_CASE("oracle: skip list of price levels vs std::set (1M ops)") { levelContainerOracle<SkipList<SkipLevel>>(66); }
TEST_CASE("oracle: flat array + bitset price levels vs std::set (1M ops)") { levelContainerOracle<FlatLevels<FlatLevel>>(67); }

TEST_CASE("trace: RB rotations/recolours, Fenwick indices and stop-heap swaps are recorded") {
    using Traced = OrderBookT<RbTree<RbLevel, RecordingTrace>, RecordingTrace>;
    th::Recorder rt, ru;
    Traced tb(100, &rt);
    OrderBookT<> ub(100, &ru);
    tb.setTraceSymbol(3);
    std::vector<TraceRecord> sink;
    auto both = [&](const OrderSpec& s) { tb.submit(s); ub.submit(s); };

    gTraceSink = &sink;
    both(th::limit(1, Side::Buy, 10, 5));
    both(th::limit(2, Side::Buy, 11, 5));
    both(th::limit(3, Side::Buy, 12, 5));  // ascending inserts: 10 rotates left under 11
    auto has = [&](TraceOp op, TraceStruct st, int32_t a, int32_t b, bool checkB) {
        for (auto& r : sink)
            if (r.op == (uint8_t)op && r.structure == (uint8_t)st && r.symbol == 3 && r.a == a && (!checkB || r.b == b)) return true;
        return false;
    };
    CHECK(has(TraceOp::RbRotateLeft, TraceStruct::BidTree, 10, 0, false));
    CHECK(has(TraceOp::RbRecolor, TraceStruct::BidTree, 11, 0, true));  // 11 turned black
    CHECK(has(TraceOp::RbRecolor, TraceStruct::BidTree, 10, 1, true));  // 10 turned red
    CHECK(has(TraceOp::FenwickTouch, TraceStruct::BidVisible, 12, 0, false));  // add(12): 12, 16, 32, 64
    CHECK(has(TraceOp::FenwickTouch, TraceStruct::BidVisible, 64, 0, false));

    sink.clear();
    both(th::limit(4, Side::Sell, 11, 100, Tif::Fok));  // FOK: suffix(11) = total - prefix(10), rejected
    CHECK(has(TraceOp::FenwickTouch, TraceStruct::BidVisible, 10, 0, false));  // prefix(10): 10, 8
    CHECK(has(TraceOp::FenwickTouch, TraceStruct::BidVisible, 8, 0, false));

    sink.clear();
    both(th::stop(5, Side::Buy, 50, 1));
    both(th::stop(6, Side::Buy, 40, 1));  // sifts above 50: swap positions 1 and 0
    CHECK(has(TraceOp::HeapSwap, TraceStruct::BuyStops, 1, 0, true));

    gTraceSink = nullptr;  // off: nothing recorded even in a traced build
    sink.clear();
    both(th::limit(7, Side::Buy, 13, 5));
    CHECK(sink.empty());
    CHECK(rt.ev == ru.ev);  // tracing never changes behaviour
    CHECK(tb.checkInvariants() == nullptr);
}
