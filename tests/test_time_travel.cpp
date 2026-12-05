// Gate 6: time travel. The persistent-segment-tree view of the book at a past log position must
// equal the real book obtained by replaying the command log up to that point, at 1,000 random
// positions. Positions are command boundaries (seq = last event of a command): replay can only
// stop between commands, and inside one command the engine state is not observable anyway.
#include <algorithm>
#include <cstdio>
#include <vector>

#include "engine/market/exchange.hpp"
#include "engine/sim/time_travel.hpp"
#include "tests/framework/test.hpp"
#include "tests/session_gen.hpp"

using namespace es;

namespace {
TimeTravel::Levels bookLevels(const OrderBook& b, Side s) {
    TimeTravel::Levels out;
    const auto& t = b.levels(s);
    if (s == Side::Buy) for (auto* L = t.max(); L; L = t.prev(L)) out.push_back({L->priceTicks, (int64_t)L->totalQty});
    else for (auto* L = t.min(); L; L = t.next(L)) out.push_back({L->priceTicks, (int64_t)L->totalQty});
    return out;
}

void timeTravelVsReplay(uint64_t seed, int steps, size_t nodeBudget, bool expectCut) {
    ExchangeConfig cfg;
    cfg.symbols = 3;
    cfg.maxTicks = 1000;
    Exchange ex(cfg);
    TimeTravel tt;
    tt.reset(cfg.symbols, cfg.maxTicks, nodeBudget);
    ex.setDepthObserver(&tt);
    th::SessionGen gen(seed, true);
    gen.setup(ex, 8);
    std::vector<size_t> cmdEnd, logEnd;  // after each step: commands so far, events so far
    for (int i = 0; i < steps; ++i) {
        gen.step(ex);
        cmdEnd.push_back(ex.commands().size());
        logEnd.push_back(ex.log().size());
    }
    // 1,000 random command boundaries within the retained history, checked in one replay pass.
    Rng rng(seed * 31 + 7);
    std::vector<size_t> picks;
    while (picks.size() < 1000) {
        size_t i = rng.below(cmdEnd.size());
        if (logEnd[i] > 0 && logEnd[i] - 1 >= tt.oldestSeq()) picks.push_back(i);
    }
    std::sort(picks.begin(), picks.end());
    Exchange re(cfg);
    size_t applied = 0;
    int bad = 0;
    long levelsCompared = 0;
    TimeTravel::Levels got;
    for (size_t i : picks) {
        while (applied < cmdEnd[i]) re.apply(ex.commands()[applied++]);
        uint64_t seq = logEnd[i] - 1;
        for (uint32_t s = 0; s < cfg.symbols; ++s)
            for (Side side : {Side::Buy, Side::Sell}) {
                TimeTravel::Levels want = bookLevels(re.book(s), side);
                if (!tt.levels(s, side, seq, SIZE_MAX, got) || got != want) {
                    if (++bad <= 3) std::printf("    mismatch at seq %llu sym %u side %d\n", (unsigned long long)seq, s, (int)side);
                }
                levelsCompared += (long)want.size();
            }
    }
    std::printf("    %zu events, %zu versions, %zu nodes, oldest seq %llu, %ld levels compared\n", ex.log().size(),
                tt.versionCount(), tt.nodes(), (unsigned long long)tt.oldestSeq(), levelsCompared);
    CHECK_EQ(bad, 0);
    CHECK(levelsCompared > 10'000);
    CHECK_EQ(tt.oldestSeq() > 0, expectCut);
    if (expectCut) {  // positions before the cut are reported as unavailable, not answered wrongly
        CHECK(!tt.levels(0, Side::Buy, tt.oldestSeq() - 1, 10, got));
    }
}
}  // namespace

TEST_CASE("time travel: depth at 1,000 random past positions == replayed book (full history)") {
    timeTravelVsReplay(606, 150'000, SIZE_MAX, false);
}

TEST_CASE("time travel: memory guard cuts old history and stays exact after the cut") {
    timeTravelVsReplay(607, 150'000, 400'000, true);
}
