// Oracle tests (gate 3 structures): Fenwick depth index and the indexed stop heap,
// 1,000,000 random operations each against plain-array / linear-scan versions.
#include <algorithm>
#include <vector>

#include "engine/ds/fenwick.hpp"
#include "engine/ds/heap.hpp"
#include "engine/sim/rng.hpp"
#include "tests/framework/test.hpp"

using namespace es;

constexpr int kOps = 1'000'000;

TEST_CASE("oracle: Fenwick tree vs plain array (1M ops)") {
    constexpr int N = 1000;
    Fenwick<> f(N);
    std::vector<int64_t> a(N + 1, 0);
    Rng rng(5);
    int bad = 0;
    for (int op = 0; op < kOps; ++op) {
        int i = (int)rng.range(1, N);
        int64_t d = rng.range(-a[i], 100);  // keep point values non-negative (quantities)
        f.add(i, d);
        a[i] += d;
        int q = (int)rng.range(0, N);
        int64_t s = 0;
        for (int j = 1; j <= q; ++j) s += a[j];
        if (f.prefix(q) != s) ++bad;
        int64_t total = 0;
        for (int j = 1; j <= N; ++j) total += a[j];
        if (f.total() != total) ++bad;
        // lowerBound: smallest t with prefix(t) >= target, or N+1.
        int64_t target = rng.range(1, total + 10);
        int want = N + 1;
        int64_t run = 0;
        for (int j = 1; j <= N; ++j) { run += a[j]; if (run >= target) { want = j; break; } }
        if (f.lowerBound(target) != want) ++bad;
        if (op % 10000 == 0 && Fenwick<>::build(a) != f.raw()) ++bad;
    }
    CHECK_EQ(bad, 0);
}

namespace {
struct HItem { int key; uint64_t seq; int32_t heapIdx = -1; };
struct HBefore { bool operator()(const HItem* a, const HItem* b) const { return a->key != b->key ? a->key < b->key : a->seq < b->seq; } };
}

TEST_CASE("oracle: indexed binary heap vs sorted scan (1M ops)") {
    constexpr int K = 2000;
    std::vector<HItem> items(K);
    PtrHeap<HItem, HBefore> h;
    std::vector<HItem*> o;  // members
    Rng rng(6);
    uint64_t seq = 0;
    int bad = 0;
    for (int op = 0; op < kOps; ++op) {
        uint32_t r = (uint32_t)rng.below(100);
        int growBias = ((op / 50000) % 2 == 0) ? 50 : 30;
        if (r < (uint32_t)growBias && o.size() < (size_t)K) {
            HItem* x = nullptr;
            for (;;) { x = &items[rng.below(K)]; if (x->heapIdx < 0) break; }
            x->key = (int)rng.below(300);
            x->seq = ++seq;
            h.push(x);
            o.push_back(x);
        } else if (r < 75 && !o.empty()) {
            auto it = std::min_element(o.begin(), o.end(), HBefore{});
            HItem* t = h.pop();
            if (t != *it) ++bad;
            o.erase(it);
        } else if (!o.empty()) {  // remove an arbitrary element (stop cancel)
            size_t i = rng.below(o.size());
            h.remove(o[i]);
            o.erase(o.begin() + i);
        }
        if (h.size() != o.size()) ++bad;
        if (!o.empty() && h.top() != *std::min_element(o.begin(), o.end(), HBefore{})) ++bad;
        if (op % 1000 == 0 && !h.check()) ++bad;
    }
    CHECK(h.check());
    CHECK_EQ(bad, 0);
}
