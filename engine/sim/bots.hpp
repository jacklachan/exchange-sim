// The five trading bots of spec 5.9. Each bot owns one account and trades through the same
// Exchange gateway as the human (margin checks, validation, the command log). All randomness
// comes from the Simulation's single seeded Rng, passed in on every call, and all arithmetic is
// integer (no floating point, no libm): the same seed gives the same orders on every platform.
//
// A bot is woken by the Simulation's scheduler; act() places/cancels orders at the current
// simulated time and returns how long to sleep before the next wake.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

#include "engine/market/exchange.hpp"
#include "engine/sim/clock.hpp"
#include "engine/sim/rng.hpp"

namespace es {

enum class BotKind : uint8_t { MarketMaker = 0, Noise = 1, Momentum = 2, MeanReversion = 3, Whale = 4 };
inline const char* botKindName(BotKind k) {
    static const char* names[] = {"market maker", "noise", "momentum", "mean reversion", "whale"};
    return names[(int)k];
}

inline constexpr uint64_t kNsPerMs = 1'000'000ull;

// Small order builders shared by bots and scenario scripts.
inline OrderRequest limitOrder(uint32_t acct, uint32_t sym, Side s, int32_t px, uint32_t qty, Tif tif = Tif::Gtc, uint32_t peak = 0) {
    OrderRequest r; r.account = acct; r.symbol = sym; r.side = s; r.price = px; r.qty = qty; r.tif = tif; r.peak = peak; return r;
}
inline OrderRequest marketOrder(uint32_t acct, uint32_t sym, Side s, uint32_t qty) {
    OrderRequest r; r.account = acct; r.symbol = sym; r.side = s; r.type = OrderType::Market; r.qty = qty; return r;
}
inline OrderRequest stopOrder(uint32_t acct, uint32_t sym, Side s, int32_t trigger, uint32_t qty) {
    OrderRequest r; r.account = acct; r.symbol = sym; r.side = s; r.type = OrderType::Stop; r.stopPrice = trigger; r.qty = qty; return r;
}

class Bot {
public:
    Bot(BotKind k, uint32_t account, uint32_t symbol, int32_t refPrice) : kind(k), account(account), symbol(symbol), ref(refPrice) {}
    virtual ~Bot() = default;
    virtual uint64_t act(Exchange& ex, Rng& rng) = 0;  // returns ns until the next wake
    virtual uint64_t firstWake(Rng& rng) { return 1 + rng.below(kNsPerSec / 2); }  // spread the start

    const BotKind kind;
    const uint32_t account, symbol;
    const int32_t ref;  // reference ("fundamental") price in ticks

protected:
    // Last trade price, or the reference price before the first trade.
    int32_t lastOrRef(const Exchange& ex, uint32_t sym) const {
        const OrderBook& b = ex.book(sym);
        return b.hasLastPrice() ? b.lastPrice() : ref;
    }
    int32_t clampPx(const Exchange& ex, int64_t p) const { return (int32_t)std::clamp<int64_t>(p, 1, ex.config().maxTicks); }
    void cancelIfLive(Exchange& ex, uint64_t& id) {  // skip ids that already filled (no pointless rejects)
        if (id && ex.book(symbol).find(id)) ex.cancel(account, id);
        id = 0;
    }
    static uint64_t jitter(Rng& rng, uint64_t base) { return base - base / 4 + rng.below(base / 2 + 1); }  // base +- 25%
};

// Quotes `levels` bids and asks around a fair price and cancels/replaces all of them on every
// wake (that cancel/replace churn is most of a real market's messages). Fair = last price pulled
// 1/pullDiv of the way back to the reference, which keeps the price from wandering off. Quotes
// are skewed against inventory: long -> both quotes move down (sell more readily, buy less).
// quoteWar: instead of a fixed spread, overbid the best bid / undercut the best ask of everyone
// else by one tick until the spread is tight, then back off and start again (spec 6.3 #5).
class MarketMaker : public Bot {
public:
    struct Params {
        int levels = 3;
        int32_t halfSpread = 2, step = 2;
        uint32_t minQty = 50, maxQty = 200;
        int64_t sharesPerSkewTick = 400;
        int32_t pullDiv = 4;
        uint64_t intervalNs = 100 * kNsPerMs;
        bool quoteWar = false;
    };
    MarketMaker(const Exchange& ex, uint32_t account, uint32_t symbol, int32_t refPrice, Params p)
        : Bot(BotKind::MarketMaker, account, symbol, refPrice), p_(p), startShares_(ex.account(account).shares[symbol]) {}

    uint64_t act(Exchange& ex, Rng& rng) override {
        for (uint64_t& id : quotes_) cancelIfLive(ex, id);
        quotes_.clear();
        if (ex.status(symbol) == SymbolStatus::Closed) return jitter(rng, p_.intervalNs);
        int32_t last = lastOrRef(ex, symbol);
        int32_t fair = last + (ref - last) / p_.pullDiv;
        int32_t bid, ask;
        if (p_.quoteWar) {
            const OrderBook& b = ex.book(symbol);  // own quotes are cancelled: best = the rival's
            bid = b.bestBid() && b.bestBid() + 1 < fair ? b.bestBid() + 1 : fair - p_.halfSpread - 3;
            ask = b.bestAsk() && b.bestAsk() - 1 > fair ? b.bestAsk() - 1 : fair + p_.halfSpread + 3;
        } else {
            int64_t inv = ex.account(account).shares[symbol] - startShares_;
            int32_t skew = (int32_t)std::clamp<int64_t>(-inv / p_.sharesPerSkewTick, -10, 10);
            bid = fair - p_.halfSpread + skew;
            ask = fair + p_.halfSpread + skew;
        }
        for (int i = 0; i < p_.levels; ++i) {
            quote(ex, rng, Side::Buy, clampPx(ex, bid - i * p_.step));
            quote(ex, rng, Side::Sell, clampPx(ex, ask + i * p_.step));
        }
        return jitter(rng, p_.intervalNs);
    }

private:
    void quote(Exchange& ex, Rng& rng, Side s, int32_t px) {
        SubmitResult r = ex.submit(limitOrder(account, symbol, s, px, (uint32_t)rng.range(p_.minQty, p_.maxQty)));
        if (r.ok()) quotes_.push_back(r.orderId);
    }
    Params p_;
    int64_t startShares_;
    std::vector<uint64_t> quotes_;
};

// Background liquidity: Poisson arrivals (approximated by 1 ms Bernoulli trials, i.e. geometric
// gaps - integer-only, so identical everywhere), random side and size, limit prices near the
// last price (pulled a little towards the reference, so prices mean-revert instead of drifting
// into the 5% breaker every few minutes) or (sometimes) market orders. Keeps at most maxResting own orders, cancelling the
// oldest, so the book does not fill up with stale noise.
class NoiseTrader : public Bot {
public:
    struct Params {
        uint32_t perMille = 5;      // arrival probability per simulated ms (5 -> ~5 per second)
        uint32_t maxQty = 100;
        int32_t maxOffset = 10;     // limit price within last +- maxOffset ticks
        uint32_t marketPct = 20;
        size_t maxResting = 8;
        int32_t pullDiv = 4;        // limit prices centre on last pulled 1/pullDiv towards ref
    };
    NoiseTrader(uint32_t account, uint32_t symbol, int32_t refPrice, Params p) : Bot(BotKind::Noise, account, symbol, refPrice), p_(p) {}

    uint64_t act(Exchange& ex, Rng& rng) override {
        SymbolStatus st = ex.status(symbol);
        if (st != SymbolStatus::Closed) {
            Side side = rng.chance(50) ? Side::Buy : Side::Sell;
            uint32_t qty = (uint32_t)rng.range(1, p_.maxQty);
            if (st == SymbolStatus::Open && rng.chance(p_.marketPct)) {
                ex.submit(marketOrder(account, symbol, side, qty));
            } else {
                int32_t last = lastOrRef(ex, symbol);  // anchored like the market maker's fair price
                int32_t px = clampPx(ex, last + (ref - last) / p_.pullDiv + rng.range(-p_.maxOffset, p_.maxOffset));
                SubmitResult r = ex.submit(limitOrder(account, symbol, side, px, qty));
                if (r.ok()) {
                    if (resting_.size() >= p_.maxResting) {
                        cancelIfLive(ex, resting_.front());
                        resting_.erase(resting_.begin());
                    }
                    resting_.push_back(r.orderId);
                }
            }
        }
        uint64_t gapMs = 1;
        while (gapMs < 10'000 && rng.below(1000) >= p_.perMille) ++gapMs;
        return gapMs * kNsPerMs;
    }

private:
    Params p_;
    std::vector<uint64_t> resting_;  // oldest first (tiny, so erase(begin) is fine)
};

// Trend follower: samples the last price; when the short moving average crosses above the long
// one it buys at market and protects the position with a sell stop below; when it crosses back
// down it sells. Those resting stops are what cascade in a sharp drop.
class Momentum : public Bot {
public:
    struct Params {
        int shortN = 5, longN = 20;
        uint64_t sampleNs = 500 * kNsPerMs;
        uint32_t qty = 200;
        int32_t stopBps = 150;  // stop-loss 1.5% under the entry
    };
    Momentum(uint32_t account, uint32_t symbol, int32_t refPrice, Params p)
        : Bot(BotKind::Momentum, account, symbol, refPrice), p_(p), samples_((size_t)p.longN, 0) {}

    uint64_t act(Exchange& ex, Rng& rng) override {
        const OrderBook& b = ex.book(symbol);
        if (!b.hasLastPrice()) return jitter(rng, p_.sampleNs);
        int32_t px = b.lastPrice();
        samples_[count_++ % samples_.size()] = px;
        if (long_ && stopId_ && !b.find(stopId_)) { long_ = false; stopId_ = 0; }  // stop fired
        if (count_ < (size_t)p_.longN) return jitter(rng, p_.sampleNs);
        int64_t s = 0, l = 0;
        for (int i = 0; i < p_.longN; ++i) {
            int32_t v = samples_[(count_ - 1 - i) % samples_.size()];
            l += v;
            if (i < p_.shortN) s += v;
        }
        int64_t diff = s * p_.longN - l * p_.shortN;  // sign of (shortMA - longMA), in integers
        int sign = diff > 0 ? 1 : diff < 0 ? -1 : 0;
        bool open = ex.status(symbol) == SymbolStatus::Open;
        if (open && prevSign_ < 0 && sign > 0 && !long_) {
            if (ex.submit(marketOrder(account, symbol, Side::Buy, p_.qty)).ok()) {
                long_ = true;
                SubmitResult st = ex.submit(stopOrder(account, symbol, Side::Sell, clampPx(ex, px - (int64_t)px * p_.stopBps / 10000), p_.qty));
                stopId_ = st.ok() ? st.orderId : 0;
            }
        } else if (open && prevSign_ > 0 && sign < 0 && long_) {
            cancelIfLive(ex, stopId_);
            ex.submit(marketOrder(account, symbol, Side::Sell, p_.qty));
            long_ = false;
        }
        if (sign != 0) prevSign_ = sign;
        return jitter(rng, p_.sampleNs);
    }

private:
    Params p_;
    std::vector<int32_t> samples_;  // ring of the last longN samples
    size_t count_ = 0;
    int prevSign_ = 0;
    bool long_ = false;
    uint64_t stopId_ = 0;
};

// Fades large moves: keeps an exponential moving average of the price (fixed point, x1024,
// alpha = 1/16) and, when the price is more than thresholdBps away from it, places a limit
// order back towards it (buy below, sell above). One working order at a time.
class MeanReversion : public Bot {
public:
    struct Params {
        uint64_t intervalNs = kNsPerSec;
        int emaShift = 4;
        int32_t thresholdBps = 100;
        uint32_t qty = 150;
    };
    MeanReversion(uint32_t account, uint32_t symbol, int32_t refPrice, Params p) : Bot(BotKind::MeanReversion, account, symbol, refPrice), p_(p) {}

    uint64_t act(Exchange& ex, Rng& rng) override {
        const OrderBook& b = ex.book(symbol);
        if (!b.hasLastPrice() || ex.status(symbol) == SymbolStatus::Closed) return jitter(rng, p_.intervalNs);
        int64_t px = b.lastPrice();
        if (ema_ == 0) ema_ = px << 10;
        ema_ += ((px << 10) - ema_) >> p_.emaShift;
        int64_t devBps = ((px << 10) - ema_) * 10000 / ema_;
        cancelIfLive(ex, orderId_);
        SubmitResult r;
        if (devBps < -p_.thresholdBps) r = ex.submit(limitOrder(account, symbol, Side::Buy, clampPx(ex, px + 1), p_.qty));
        else if (devBps > p_.thresholdBps) r = ex.submit(limitOrder(account, symbol, Side::Sell, clampPx(ex, px - 1), p_.qty));
        if (r.orderId) orderId_ = r.orderId;
        return jitter(rng, p_.intervalNs);
    }

private:
    Params p_;
    int64_t ema_ = 0;
    uint64_t orderId_ = 0;
};

// Every minute or so picks a random symbol and side and sends a large iceberg limit order a
// little through the market: it sweeps a few levels, then rests showing only `peak` shares and
// refills as it trades (spec 5.3). The previous iceberg is cancelled first.
class Whale : public Bot {
public:
    struct Params {
        uint64_t minGapNs = 40 * kNsPerSec, maxGapNs = 90 * kNsPerSec;
        uint32_t minQty = 4000, maxQty = 12000, peak = 300;
        int32_t aggressBps = 60;  // limit 0.6% through the last price
    };
    Whale(uint32_t account, uint32_t symbols, const std::vector<int32_t>& refs, Params p)
        : Bot(BotKind::Whale, account, 0, refs[0]), p_(p), symbols_(symbols), refs_(refs) {}

    uint64_t firstWake(Rng& rng) override { return nextGap(rng); }
    uint64_t act(Exchange& ex, Rng& rng) override {
        if (orderId_ && ex.book(orderSym_).find(orderId_)) ex.cancel(account, orderId_);
        orderId_ = 0;
        uint32_t sym = (uint32_t)rng.below(symbols_);
        Side side = rng.chance(50) ? Side::Buy : Side::Sell;
        const OrderBook& b = ex.book(sym);
        int64_t last = b.hasLastPrice() ? b.lastPrice() : refs_[sym];
        int64_t off = last * p_.aggressBps / 10000;
        uint32_t qty = (uint32_t)rng.range(p_.minQty, p_.maxQty);
        if (ex.status(sym) != SymbolStatus::Closed) {
            SubmitResult r = ex.submit(limitOrder(account, sym, side, clampPx(ex, side == Side::Buy ? last + off : last - off), qty, Tif::Gtc, p_.peak));
            orderId_ = r.orderId;
            orderSym_ = sym;
        }
        return nextGap(rng);
    }

private:
    uint64_t nextGap(Rng& rng) { return (uint64_t)rng.range((int64_t)p_.minGapNs, (int64_t)p_.maxGapNs); }
    Params p_;
    uint32_t symbols_;
    std::vector<int32_t> refs_;
    uint64_t orderId_ = 0;
    uint32_t orderSym_ = 0;
};

}  // namespace es
