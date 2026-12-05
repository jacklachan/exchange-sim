// Oracle tests: every hand-written structure vs an obviously-correct standard-library version,
// 1,000,000 random operations each (tests may use std containers; engine/ may not).
#include <algorithm>
#include <set>
#include <unordered_map>
#include <vector>

#include "engine/ds/hash_map.hpp"
#include "engine/ds/intrusive_list.hpp"
#include "engine/ds/object_pool.hpp"
#include "engine/ds/rb_tree.hpp"
#include "engine/sim/rng.hpp"
#include "tests/framework/test.hpp"

using namespace es;

constexpr int kOps = 1'000'000;

namespace {
struct TNode {
    int32_t priceTicks = 0;
    TNode *left = nullptr, *right = nullptr, *parent = nullptr;
    bool red = false;
};
}  // namespace

TEST_CASE("oracle: red-black tree vs std::set (1M ops)") {
    constexpr int K = 4096;
    std::vector<TNode> nodes(K);
    for (int i = 0; i < K; ++i) nodes[i].priceTicks = i;
    std::vector<bool> in(K, false);
    RbTree<TNode> t;
    std::set<int> o;
    Rng rng(1);
    int bad = 0;
    for (int op = 0; op < kOps; ++op) {
        // Alternate growing and shrinking phases so the tree is sometimes empty, sometimes ~4000.
        int insertBias = ((op / 50000) % 2 == 0) ? 70 : 30;
        int k = (int)rng.below(K);
        if (!in[k] && rng.chance(insertBias)) { t.insert(&nodes[k]); o.insert(k); in[k] = true; }
        else if (in[k] && !rng.chance(insertBias)) { t.erase(&nodes[k]); o.erase(k); in[k] = false; }
        // queries
        int q = (int)rng.below(K);
        TNode* f = t.find(q);
        if ((f != nullptr) != (o.count(q) == 1) || (f && f->priceTicks != q)) ++bad;
        if (t.size() != o.size()) ++bad;
        if (!o.empty()) {
            if (!t.min() || t.min()->priceTicks != *o.begin() || !t.max() || t.max()->priceTicks != *o.rbegin()) ++bad;
            if (f) {
                auto it = o.find(q);
                auto nx = std::next(it);
                TNode* n = t.next(f);
                if ((nx == o.end()) != (n == nullptr) || (n && n->priceTicks != *nx)) ++bad;
                TNode* p = t.prev(f);
                if ((it == o.begin()) != (p == nullptr) || (p && p->priceTicks != *std::prev(it))) ++bad;
            }
        } else if (t.min() || t.max()) ++bad;
        if (op % 997 == 0 && !t.checkProperties()) ++bad;
    }
    CHECK(t.checkProperties());
    CHECK_EQ(bad, 0);
    // Height bound: <= 2 log2(n+1).
    for (int k = 0; k < K; ++k) if (!in[k]) { t.insert(&nodes[k]); in[k] = true; }
    CHECK(t.checkProperties());
    CHECK(t.height() <= 2 * 12 + 1);
    // Sorted insert (worst case for a plain BST) stays balanced.
    RbTree<TNode> s;
    std::vector<TNode> seq(100000);
    for (int i = 0; i < 100000; ++i) { seq[i].priceTicks = i; s.insert(&seq[i]); }
    CHECK(s.checkProperties());
    CHECK(s.height() <= 2 * 17 + 1);
}

namespace {
struct LItem { int id; LItem *prev = nullptr, *next = nullptr; bool in = false; };
}

TEST_CASE("oracle: intrusive list vs std::vector (1M ops)") {
    constexpr int K = 300;
    std::vector<LItem> items(K);
    for (int i = 0; i < K; ++i) items[i].id = i;
    IntrusiveList<LItem> l;
    std::vector<int> o;
    Rng rng(2);
    int bad = 0;
    for (int op = 0; op < kOps; ++op) {
        int k = (int)rng.below(K);
        uint32_t r = (uint32_t)rng.below(100);
        if (!items[k].in) { l.pushBack(&items[k]); o.push_back(k); items[k].in = true; }
        else if (r < 30 && l.front()) {  // pop front (what matching does)
            int f = l.front()->id;
            l.remove(l.front()); items[f].in = false;
            if (o.front() != f) ++bad;
            o.erase(o.begin());
        } else {  // unlink from the middle (what cancel does)
            l.remove(&items[k]); items[k].in = false;
            o.erase(std::find(o.begin(), o.end(), k));
        }
        if (l.size() != o.size()) ++bad;
        if (!o.empty() && (l.front()->id != o.front() || l.back()->id != o.back())) ++bad;
        if (op % 1000 == 0) {
            size_t i = 0;
            for (LItem* x = l.front(); x; x = x->next, ++i) if (i >= o.size() || x->id != o[i]) { ++bad; break; }
            size_t j = o.size();
            for (LItem* x = l.back(); x; x = x->prev) if (j == 0 || x->id != o[--j]) { ++bad; break; }
        }
    }
    CHECK_EQ(bad, 0);
}

TEST_CASE("oracle: open-addressing hash map vs std::unordered_map (1M ops)") {
    HashMap<uint64_t> h;
    std::unordered_map<uint64_t, uint64_t> o;
    Rng rng(3);
    int bad = 0;
    for (int op = 0; op < kOps; ++op) {
        // Mostly a dense key range (forces long probe runs and backward shifts) plus wild keys.
        uint64_t k = rng.chance(90) ? rng.below(20000) : rng.next() >> 1;
        int growBias = ((op / 100000) % 2 == 0) ? 60 : 40;
        uint32_t r = (uint32_t)rng.below(100);
        if (r < (uint32_t)growBias) {
            uint64_t v = rng.next();
            bool ins = h.insert(k, v);
            bool oins = o.emplace(k, v).second;
            if (ins != oins) ++bad;
        } else {
            if (h.erase(k) != (o.erase(k) == 1)) ++bad;
        }
        uint64_t q = rng.chance(90) ? rng.below(20000) : rng.next() >> 1;
        uint64_t* f = h.find(q);
        auto it = o.find(q);
        if ((f != nullptr) != (it != o.end()) || (f && *f != it->second)) ++bad;
        if (h.size() != o.size()) ++bad;
        if (op % 100000 == 0) {
            size_t n = 0;
            h.forEach([&](uint64_t key, uint64_t v) { ++n; auto i = o.find(key); if (i == o.end() || i->second != v) ++bad; });
            if (n != o.size()) ++bad;
        }
    }
    CHECK_EQ(bad, 0);
    CHECK(h.size() * 10 <= h.capacity() * 7);
}

namespace {
struct PItem { uint64_t a, b; };
}

TEST_CASE("oracle: object pool vs live-set (1M ops)") {
    ObjectPool<PItem, 256> pool;
    std::vector<std::pair<PItem*, uint64_t>> live;
    std::set<PItem*> addrs;
    Rng rng(4);
    int bad = 0;
    for (int op = 0; op < kOps; ++op) {
        bool grow = ((op / 50000) % 2 == 0) ? rng.chance(60) : rng.chance(40);
        if (grow || live.empty()) {
            uint64_t stamp = rng.next();
            PItem* p = pool.alloc(PItem{stamp, ~stamp});
            if (!addrs.insert(p).second) ++bad;  // address handed out twice
            live.push_back({p, stamp});
        } else {
            size_t i = rng.below(live.size());
            auto [p, stamp] = live[i];
            if (p->a != stamp || p->b != ~stamp) ++bad;  // someone overwrote a live object
            pool.free(p);
            addrs.erase(p);
            live[i] = live.back();
            live.pop_back();
        }
        if (pool.live() != live.size()) ++bad;
    }
    for (auto& [p, stamp] : live) if (p->a != stamp) ++bad;
    CHECK_EQ(bad, 0);
    CHECK(pool.capacity() >= live.size());
}

