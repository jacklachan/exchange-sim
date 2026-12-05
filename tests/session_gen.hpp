// Random multi-symbol exchange sessions for conservation / replay / determinism tests.
// Drives the public Exchange API only, so everything it does is in the command log.
#pragma once
#include <utility>
#include <vector>

#include "engine/market/exchange.hpp"
#include "engine/sim/rng.hpp"

namespace th {
using namespace es;

struct SessionGen {
    Rng rng;
    bool auctions;               // include call auctions and price jumps (halts)
    std::vector<int32_t> mid;
    std::vector<std::pair<uint64_t, uint32_t>> live;  // (order id, owner) recently accepted

    SessionGen(uint64_t seed, bool withAuctions) : rng(seed), auctions(withAuctions) {}

    void setup(Exchange& ex, int accounts) {
        mid.assign(ex.symbolCount(), ex.config().maxTicks / 2);
        for (int i = 0; i < accounts; ++i) ex.openAccount(rng.range(5'000'000, 500'000'000), rng.range(500, 20'000));
    }

    void step(Exchange& ex) {
        uint32_t sym = (uint32_t)rng.below(ex.symbolCount());
        int32_t& m = mid[sym];
        if (rng.chance(5)) m += (int32_t)rng.range(-1, 1);
        if (auctions && rng.below(3000) == 0) m += (rng.chance(50) ? 1 : -1) * m / 12;  // ~8% jump
        m = std::clamp<int32_t>(m, 200, ex.config().maxTicks - 200);
        uint32_t r = (uint32_t)rng.below(1000);
        if (r < 6) { ex.advanceTime((uint64_t)rng.range(1, 40) * kNsPerSec / 10); return; }
        if (auctions && r < 8) {
            if (ex.status(sym) == SymbolStatus::Auction) ex.endAuction(sym, rng.chance(10));
            else ex.beginAuction(sym);
            return;
        }
        if (r < 230 && !live.empty()) {
            auto [id, owner] = live[rng.below(live.size())];
            ex.cancel(rng.chance(95) ? owner : (uint32_t)rng.below(ex.accountCount()), id);
            return;
        }
        if (r < 330 && !live.empty()) {
            auto [id, owner] = live[rng.below(live.size())];
            ex.modify(owner, id, rng.chance(60) ? m + (int32_t)rng.range(-8, 8) : m, (uint32_t)rng.range(1, 300));
            return;
        }
        OrderRequest q;
        q.account = (uint32_t)rng.below(ex.accountCount() + (rng.below(500) == 0));  // rarely unknown
        q.symbol = sym;
        q.side = rng.chance(50) ? Side::Buy : Side::Sell;
        q.qty = (uint32_t)rng.range(1, 300);
        int32_t off = (int32_t)rng.range(-6, 6);
        q.price = q.side == Side::Buy ? m - off : m + off;
        uint32_t t = (uint32_t)rng.below(100);
        if (t < 10) { q.type = OrderType::Market; q.price = 0; if (rng.chance(10)) q.tif = Tif::Fok; }
        else if (t < 18) q.tif = Tif::Ioc;
        else if (t < 24) q.tif = Tif::Fok;
        else if (t < 30) { q.type = OrderType::Stop; q.stopPrice = q.side == Side::Buy ? m + (int32_t)rng.range(1, 10) : m - (int32_t)rng.range(1, 10); q.price = 0; }
        else if (t < 35) { q.type = OrderType::StopLimit; q.stopPrice = q.side == Side::Buy ? m + (int32_t)rng.range(1, 10) : m - (int32_t)rng.range(1, 10); q.price = q.stopPrice + (q.side == Side::Buy ? 2 : -2); }
        else if (t < 42 && q.qty > 1) q.peak = (uint32_t)rng.range(1, q.qty - 1);
        if (rng.below(300) == 0) q.qty = 0;  // invalid on purpose
        if (rng.below(300) == 0) q.price = -5;
        SubmitResult res = ex.submit(q);
        if (res.ok() && q.type != OrderType::Market && q.tif == Tif::Gtc) {
            if (live.size() < 512) live.push_back({res.orderId, q.account});
            else live[rng.below(live.size())] = {res.orderId, q.account};
        }
    }
};

}  // namespace th
