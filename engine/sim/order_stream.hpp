// Seeded random order-stream generator for one book. Drives the differential test and is a
// starting point for benchmark workloads. Same seed => same stream.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

#include "engine/book/order_types.hpp"
#include "engine/sim/rng.hpp"

namespace es {

enum class CmdKind : uint8_t { New, Cancel, Modify, BeginAuction, Uncross };

struct BookCommand {
    CmdKind kind = CmdKind::New;
    OrderSpec spec;       // New
    uint64_t id = 0;      // Cancel / Modify target (may be dead or unknown on purpose)
    int32_t price = 0;    // Modify
    uint32_t qty = 0;     // Modify
};

struct StreamConfig {
    int32_t maxTicks = 256;
    int32_t spread = 10;       // prices land within mid +- spread
    uint32_t maxQty = 100;
    bool advancedTypes = true; // IOC, FOK, iceberg, stop, stop-limit
    bool auctions = true;      // occasional call auctions
};

class OrderStream {
public:
    OrderStream(uint64_t seed, StreamConfig cfg) : rng_(seed), cfg_(cfg), mid_(cfg.maxTicks / 2) {}

    BookCommand next() {
        BookCommand c;
        // Slow random walk of the mid so stops trigger and levels come and go.
        if (rng_.chance(5)) mid_ = std::clamp<int32_t>(mid_ + (int32_t)rng_.range(-1, 1), cfg_.spread + 2, cfg_.maxTicks - cfg_.spread - 2);
        if (cfg_.auctions) {
            if (!inAuction_ && rng_.below(4000) == 0) { inAuction_ = true; auctionLeft_ = (int)rng_.range(20, 400); c.kind = CmdKind::BeginAuction; return c; }
            if (inAuction_ && --auctionLeft_ <= 0) { inAuction_ = false; c.kind = CmdKind::Uncross; return c; }
        }
        uint32_t r = (uint32_t)rng_.below(100);
        if (r < 22 && !recent_.empty()) { c.kind = CmdKind::Cancel; c.id = pickId(); return c; }
        if (r < 34 && !recent_.empty()) {
            c.kind = CmdKind::Modify;
            c.id = pickId();
            uint32_t m = (uint32_t)rng_.below(10);
            c.price = m < 6 ? 0 : price();          // 0 = "keep price": caller substitutes current price
            c.qty = qty();
            return c;
        }
        OrderSpec& s = c.spec;
        s.id = nextId_++;
        s.account = rng_.below(8);
        s.side = rng_.chance(50) ? Side::Buy : Side::Sell;
        s.qty = qty();
        s.price = limitPrice(s.side);
        uint32_t t = (uint32_t)rng_.below(100);
        if (!cfg_.advancedTypes) {
            if (t < 15) { s.type = OrderType::Market; s.price = 0; }
        } else if (t < 10) {
            s.type = OrderType::Market; s.price = 0;
            if (rng_.chance(15)) s.tif = Tif::Fok;
        } else if (t < 20) {
            s.tif = Tif::Ioc;
        } else if (t < 28) {
            s.tif = Tif::Fok;
        } else if (t < 36) {
            s.type = OrderType::Stop; s.price = 0;
            s.stopPrice = stopPrice(s.side);
        } else if (t < 44) {
            s.type = OrderType::StopLimit;
            s.stopPrice = stopPrice(s.side);
            s.price = std::clamp<int32_t>(s.stopPrice + (s.side == Side::Buy ? 1 : -1) * (int32_t)rng_.range(0, 3), 1, cfg_.maxTicks);
        } else if (t < 54 && s.qty > 1) {
            s.peak = (uint32_t)rng_.range(1, s.qty - 1);  // iceberg
        }
        // Only orders that can rest are worth targeting with cancel/modify later.
        if (s.type != OrderType::Market && s.tif == Tif::Gtc) remember(s.id);
        return c;
    }

    bool inAuction() const { return inAuction_; }

private:
    int32_t price() { return std::clamp<int32_t>(mid_ + (int32_t)rng_.range(-cfg_.spread, cfg_.spread), 1, cfg_.maxTicks); }
    // Half passive, half marketable around the mid, so a book builds and trades happen.
    int32_t limitPrice(Side s) {
        int32_t off = (int32_t)rng_.range(-cfg_.spread / 2, cfg_.spread / 2);
        return std::clamp<int32_t>(s == Side::Buy ? mid_ - off : mid_ + off, 1, cfg_.maxTicks);
    }
    uint32_t qty() { return (uint32_t)rng_.range(1, cfg_.maxQty); }
    int32_t stopPrice(Side s) {
        int32_t d = (int32_t)rng_.range(0, cfg_.spread);
        return std::clamp<int32_t>(s == Side::Buy ? mid_ + d : mid_ - d, 1, cfg_.maxTicks);
    }
    // Mostly one of the last 64 restable ids (likely alive), some from a reservoir of older ids
    // (so old orders get cancelled too), sometimes an id that never existed.
    uint64_t pickId() {
        if (rng_.below(50) == 0) return nextId_ + 1000;
        if (rng_.chance(70)) return recent_[rng_.below(recent_.size())];
        return pool_[rng_.below(pool_.size())];
    }
    void remember(uint64_t id) {
        if (recent_.size() < 64) recent_.push_back(id);
        else recent_[recentPos_++ % 64] = id;  // FIFO window
        if (pool_.size() < 1024) pool_.push_back(id);
        else pool_[rng_.below(pool_.size())] = id;
    }

    Rng rng_;
    StreamConfig cfg_;
    int32_t mid_;
    uint64_t nextId_ = 1;
    std::vector<uint64_t> recent_, pool_;
    size_t recentPos_ = 0;
    bool inAuction_ = false;
    int auctionLeft_ = 0;
};

}  // namespace es
