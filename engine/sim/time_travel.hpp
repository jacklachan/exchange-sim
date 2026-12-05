// Time travel (spec 5.8): the visible depth of every book at any past log position.
//
// Per symbol, one persistent segment tree node pool holds both sides. Each depth change from
// the exchange (DepthObserver) path-copies O(log P) nodes into a new version; versions_[sym]
// is the array "sequence number -> (bid root, ask root)". Changes stamped with the same log
// position are folded into one version (nobody can observe the state between them).
// Query: binary search the version whose seq is the last <= the asked seq, then walk its tree.
//
// Memory guard: when the pools pass `nodeBudget` nodes, history is cut: every symbol restarts
// from one version holding its current depth, and oldestSeq() moves forward. Older positions are
// then answered by the caller via replay of the command log (spec 5.8's checkpoint fallback).
#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "engine/ds/persistent_segtree.hpp"
#include "engine/market/exchange.hpp"

namespace es {

class TimeTravel : public DepthObserver {
public:
    using Levels = std::vector<std::pair<int32_t, int64_t>>;  // (tick, visible qty)

    void reset(uint32_t symbols, int32_t maxTicks, size_t nodeBudget = 4'000'000) {
        budget_ = nodeBudget;
        oldest_ = 0;
        trees_.assign(symbols, PersistentSegTree(maxTicks));
        versions_.assign(symbols, std::vector<Version>{Version{0, 0, 0}});  // empty books at seq 0
    }

    void onDepth(uint32_t sym, Side side, int32_t price, int64_t delta, uint64_t seq) override {
        std::vector<Version>& vs = versions_[sym];
        Version v = vs.back();
        int32_t& root = side == Side::Buy ? v.bid : v.ask;
        root = trees_[sym].update(root, price, delta);
        v.seq = seq;
        if (vs.back().seq == seq) vs.back() = v;
        else vs.push_back(v);
        if (nodes() > budget_) compact(seq);
    }

    // Up to k levels of one side (best first) as of log position seq (state after event seq).
    // Returns false if seq is older than the retained history.
    bool levels(uint32_t sym, Side side, uint64_t seq, size_t k, Levels& out) const {
        out.clear();
        if (seq < oldest_) return false;
        const std::vector<Version>& vs = versions_[sym];
        auto it = std::upper_bound(vs.begin(), vs.end(), seq, [](uint64_t s, const Version& v) { return s < v.seq; });
        if (it == vs.begin()) return true;  // before the first change: empty book
        const Version& v = *(it - 1);
        trees_[sym].levels(side == Side::Buy ? v.bid : v.ask, side == Side::Buy, k, out);
        return true;
    }

    uint64_t oldestSeq() const { return oldest_; }
    size_t versionCount() const {
        size_t n = 0;
        for (auto& v : versions_) n += v.size();
        return n;
    }
    size_t nodes() const {
        size_t n = 0;
        for (auto& t : trees_) n += t.nodeCount();
        return n;
    }

private:
    struct Version { uint64_t seq; int32_t bid, ask; };

    void compact(uint64_t seq) {
        Levels lv;
        for (size_t s = 0; s < trees_.size(); ++s) {
            Version cur = versions_[s].back();
            PersistentSegTree fresh(trees_[s].ticks());
            Version base{seq, 0, 0};
            trees_[s].levels(cur.bid, true, SIZE_MAX, lv);
            for (auto& [t, q] : lv) base.bid = fresh.update(base.bid, t, q);
            trees_[s].levels(cur.ask, false, SIZE_MAX, lv);
            for (auto& [t, q] : lv) base.ask = fresh.update(base.ask, t, q);
            trees_[s] = std::move(fresh);
            versions_[s].assign(1, base);
        }
        oldest_ = seq;
    }

    std::vector<PersistentSegTree> trees_;
    std::vector<std::vector<Version>> versions_;
    size_t budget_ = 0;
    uint64_t oldest_ = 0;
};

}  // namespace es
