// The six scenario presets of spec 6.3. Each = seed + exchange config + setup: accounts, bots
// and scripted injections at fixed simulated times. Because everything is deterministic, a
// preset plays out identically every time; tests/test_scenarios.cpp pins each one's event-log
// hash after `goldenNs` of simulated time.
//
// Account 0 is always the human player ("You").
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "engine/sim/bots.hpp"
#include "engine/sim/simulation.hpp"

namespace es {

namespace {

constexpr uint64_t S = kNsPerSec;
constexpr int64_t kBotCash = 200'000'000;   // tick units (price ticks x shares)
constexpr int64_t kBotShares = 50'000;      // per symbol

std::vector<SymbolInfo> sixSymbols() {
    return {{"ACME", 1000}, {"BOLT", 1500}, {"CRUX", 800}, {"DYNE", 2000}, {"EPIC", 1200}, {"FLUX", 600}};
}

std::vector<int32_t> refsOf(const std::vector<SymbolInfo>& syms) {
    std::vector<int32_t> r;
    for (auto& s : syms) r.push_back(s.refPrice);
    return r;
}

// Noise limit prices within ~0.7% of the last price, so volatility is similar in % for cheap and
// expensive stocks (a fixed tick offset made the 600-tick stock 3x as jumpy as the 2000-tick one).
NoiseTrader::Params noiseParams(int32_t ref) {
    NoiseTrader::Params p;
    p.maxOffset = std::max(3, ref / 150);
    return p;
}

// Per symbol: 1 market maker, 3 noise traders, 1 momentum, 1 mean reversion; plus 1 roaming whale.
void standardBots(Simulation& sim, const std::vector<SymbolInfo>& syms) {
    Exchange& ex = sim.mutableExchange();
    for (uint32_t s = 0; s < syms.size(); ++s) {
        const std::string& n = syms[s].name;
        int32_t ref = syms[s].refPrice;
        uint32_t mm = sim.addAccount("MM " + n, kBotCash, kBotShares);
        sim.addBot(std::make_unique<MarketMaker>(ex, mm, s, ref, MarketMaker::Params{}));
        for (int k = 1; k <= 3; ++k)
            sim.addBot(std::make_unique<NoiseTrader>(sim.addAccount("Noise " + n + " " + std::to_string(k), kBotCash, kBotShares), s, ref, noiseParams(ref)));
        sim.addBot(std::make_unique<Momentum>(sim.addAccount("Momentum " + n, kBotCash, kBotShares), s, ref, Momentum::Params{}));
        sim.addBot(std::make_unique<MeanReversion>(sim.addAccount("MeanRev " + n, kBotCash, kBotShares), s, ref, MeanReversion::Params{}));
    }
    sim.addBot(std::make_unique<Whale>(sim.addAccount("Whale", 5 * kBotCash, 4 * kBotShares), (uint32_t)syms.size(), refsOf(syms), Whale::Params{}));
}

Scenario base(int id, const char* name, uint64_t seed, uint64_t goldenNs) {
    Scenario sc;
    sc.id = id;
    sc.name = name;
    sc.seed = seed;
    sc.config.symbols = 6;
    sc.config.maxTicks = 4096;
    sc.symbols = sixSymbols();
    sc.goldenNs = goldenNs;
    return sc;
}

}  // namespace

Scenario makeScenario(int id) {
    switch (id) {
        case 1: {  // Opening bell: 30 s of pre-open order collection, then one opening auction per symbol.
            Scenario sc = base(1, "Opening bell", 101, 45 * S);
            sc.config.startInAuction = true;
            auto syms = sc.symbols;
            sc.setup = [syms](Simulation& sim) {
                sim.addAccount("You", 2'000'000, 0, true);
                standardBots(sim, syms);
                sim.schedule(30 * S, [n = (uint32_t)syms.size()](Exchange& ex) {
                    for (uint32_t s = 0; s < n; ++s) ex.endAuction(s);
                });
            };
            return sc;
        }
        case 2: {  // Normal day: 6 stocks, all bots, steady activity.
            Scenario sc = base(2, "Normal day", 202, 60 * S);
            auto syms = sc.symbols;
            sc.setup = [syms](Simulation& sim) {
                sim.addAccount("You", 2'000'000, 0, true);
                standardBots(sim, syms);
            };
            return sc;
        }
        case 3: {  // Flash crash on ACME: whale iceberg sell -> stop cascade -> breaker halt -> reopening auction.
            Scenario sc = base(3, "Flash crash", 303, 120 * S);
            auto syms = sc.symbols;
            sc.setup = [syms](Simulation& sim) {
                sim.addAccount("You", 2'000'000, 0, true);
                standardBots(sim, syms);
                uint32_t deep = sim.addAccount("Deep book", 10 * kBotCash, 4 * kBotShares);
                uint32_t crowd = sim.addAccount("Stop-loss crowd", 10 * kBotCash, 4 * kBotShares);
                uint32_t whale = sim.addAccount("Crash whale", 10 * kBotCash, 4 * kBotShares);
                uint32_t bargain = sim.addAccount("Bargain hunters", 10 * kBotCash, 4 * kBotShares);
                const int32_t ref = syms[0].refPrice;
                // Resting liquidity 1-10% away from the reference, every 5 ticks (what the cascade eats).
                sim.schedule(0, [deep, ref](Exchange& ex) {
                    for (int32_t d = 10; d <= 100; d += 5) {
                        ex.submit(limitOrder(deep, 0, Side::Buy, ref - d, 200));
                        ex.submit(limitOrder(deep, 0, Side::Sell, ref + d, 200));
                    }
                });
                // Stop-losses under the market, every 3 ticks from 1.2% to 5.1% down.
                sim.schedule(15 * S, [crowd, ref](Exchange& ex) {
                    for (int32_t d = 12; d <= 51; d += 3) ex.submit(stopOrder(crowd, 0, Side::Sell, ref - d, 300));
                });
                // The whale: 30,000 shares shown 500 at a time, limit 1.5% under the reference.
                sim.schedule(20 * S, [whale, ref](Exchange& ex) {
                    ex.submit(limitOrder(whale, 0, Side::Sell, ref - ref * 15 / 1000, 30'000, Tif::Gtc, 500));
                });
                // During the halt, buyers step in 4-7.5% under the reference. They absorb the stops
                // still pending at the reopening, so the reopening auction really restores trading.
                sim.schedule(50 * S, [bargain, ref](Exchange& ex) {
                    for (int32_t d = 40; d <= 75; d += 5) ex.submit(limitOrder(bargain, 0, Side::Buy, ref - d, 800));
                });
            };
            return sc;
        }
        case 4: {  // Fat finger: a huge FOK rejected by the Fenwick check; an order beyond buying power rejected by margin.
            Scenario sc = base(4, "Fat finger", 404, 25 * S);
            auto syms = sc.symbols;
            sc.setup = [syms](Simulation& sim) {
                uint32_t you = sim.addAccount("You", 2'000'000, 0, true);
                standardBots(sim, syms);
                uint32_t fat = sim.addAccount("Fat-finger fund", 10'000'000'000'000ll, 0);
                sim.schedule(10 * S, [fat](Exchange& ex) {  // 900,000 shares, far more than the visible asks
                    int32_t px = ex.book(0).hasLastPrice() ? ex.book(0).lastPrice() : 1000;
                    ex.submit(limitOrder(fat, 0, Side::Buy, px + px / 20, 900'000, Tif::Fok));
                });
                sim.schedule(15 * S, [you](Exchange& ex) {  // 5,000 x ~1000 ticks > 2,000,000 cash
                    int32_t px = ex.book(0).hasLastPrice() ? ex.book(0).lastPrice() : 1000;
                    ex.submit(limitOrder(you, 0, Side::Buy, px, 5'000));
                });
            };
            return sc;
        }
        case 5: {  // Cancel storm: two market makers in a quote war on ACME, cancel/replace every ~50 us each.
            Scenario sc = base(5, "Cancel storm", 505, 3 * S);
            auto syms = sc.symbols;
            sc.setup = [syms](Simulation& sim) {
                Exchange& ex = sim.mutableExchange();
                sim.addAccount("You", 2'000'000, 0, true);
                MarketMaker::Params war;
                war.levels = 1;
                war.intervalNs = 50'000;
                war.quoteWar = true;
                for (const char* n : {"Quote war A", "Quote war B"})
                    sim.addBot(std::make_unique<MarketMaker>(ex, sim.addAccount(n, kBotCash, kBotShares), 0, syms[0].refPrice, war));
                for (uint32_t s = 0; s < syms.size(); ++s) {  // light background elsewhere (and on ACME)
                    if (s > 0) sim.addBot(std::make_unique<MarketMaker>(ex, sim.addAccount("MM " + syms[s].name, kBotCash, kBotShares), s, syms[s].refPrice, MarketMaker::Params{}));
                    for (int k = 1; k <= 2; ++k)
                        sim.addBot(std::make_unique<NoiseTrader>(sim.addAccount("Noise " + syms[s].name + " " + std::to_string(k), kBotCash, kBotShares), s, syms[s].refPrice, noiseParams(syms[s].refPrice)));
                }
            };
            return sc;
        }
        case 6: {  // Free play: a normal day where the human starts with real money and some shares.
            Scenario sc = base(6, "Free play", 606, 30 * S);
            auto syms = sc.symbols;
            sc.setup = [syms](Simulation& sim) {
                sim.addAccount("You", 10'000'000, 1'000, true);
                standardBots(sim, syms);
            };
            return sc;
        }
        default: return Scenario{};
    }
}

}  // namespace es
