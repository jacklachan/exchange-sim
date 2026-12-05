// Differential harness: engine OrderBook vs brute-force ReferenceBook on a seeded random stream.
// Every event (trades included) is compared after every command; the books and the engine's
// section-8 invariants are compared every `fullCheckEvery` events and at the end.
#pragma once
#include <array>
#include <cstdio>

#include "engine/book/order_book.hpp"
#include "engine/sim/order_stream.hpp"
#include "reference/reference_book.hpp"
#include "tests/helpers.hpp"
#include "tests/snapshot.hpp"

namespace th {

struct DiffStats {
    std::array<long, 16> kinds{};     // per EvKind
    std::array<long, 4> types{};      // per OrderType submitted
    long ioc = 0, fok = 0, icebergs = 0, fokRejects = 0, auctionRejects = 0, uncrossTrades = 0;
    long cancels = 0, modifies = 0, cancelled = 0, mismatches = 0;
};

inline int32_t refPrice(const ref::ReferenceBook& r, uint64_t id) {
    for (auto* v : {&r.bids, &r.asks}) for (auto& o : *v) if (o.id == id) return o.price;
    return 0;
}

inline DiffStats runDiff(uint64_t seed, long events, long fullCheckEvery, StreamConfig cfg) {
    DiffStats st;
    Recorder re, rr;
    OrderBook eng(cfg.maxTicks, &re);
    ref::ReferenceBook rb(cfg.maxTicks, &rr);
    OrderStream gen(seed, cfg);
    for (long i = 0; i < events; ++i) {
        BookCommand c = gen.next();
        switch (c.kind) {
            case CmdKind::New:
                st.types[(int)c.spec.type]++;
                st.ioc += c.spec.tif == Tif::Ioc;
                st.fok += c.spec.tif == Tif::Fok;
                st.icebergs += c.spec.peak > 0;
                eng.submit(c.spec);
                rb.submit(c.spec);
                break;
            case CmdKind::Cancel:
                st.cancels++;
                eng.cancel(c.id);
                rb.cancel(c.id);
                break;
            case CmdKind::Modify: {
                st.modifies++;
                int32_t cur = refPrice(rb, c.id);
                int32_t px = c.price ? c.price : (cur ? cur : cfg.maxTicks / 2);
                eng.modify(c.id, px, c.qty);
                rb.modify(c.id, px, c.qty);
                break;
            }
            case CmdKind::BeginAuction: eng.beginAuction(); rb.beginAuction(); break;
            case CmdKind::Uncross: eng.uncross(); rb.uncross(); break;
        }
        if (re.ev != rr.ev) {
            std::printf("    mismatch at event %ld (seed %llu)\n", i, (unsigned long long)seed);
            dump("engine", re.ev);
            dump("reference", rr.ev);
            st.mismatches++;
            return st;
        }
        for (auto& e : re.ev) {
            st.kinds[(int)e.kind]++;
            st.fokRejects += e.kind == EvKind::Rejected && e.reason == Reason::FokUnfillable;
            st.auctionRejects += e.kind == EvKind::Rejected && e.reason == Reason::NotImmediateInAuction;
            st.uncrossTrades += e.kind == EvKind::Trade && e.side == Side::None;
            st.cancelled += e.kind == EvKind::Done && e.reason == Reason::Cancelled;
        }
        re.ev.clear();
        rr.ev.clear();
        if (fullCheckEvery && i % fullCheckEvery == 0) {
            if (const char* bad = eng.checkInvariants()) {
                std::printf("    invariant '%s' broken after event %ld\n", bad, i);
                st.mismatches++;
                return st;
            }
            if (!(snapshot(eng) == snapshot(rb))) {
                std::printf("    book snapshot differs after event %ld\n", i);
                st.mismatches++;
                return st;
            }
        }
    }
    if (const char* bad = eng.checkInvariants()) { std::printf("    final invariant '%s'\n", bad); st.mismatches++; }
    if (!(snapshot(eng) == snapshot(rb))) { std::printf("    final snapshot differs\n"); st.mismatches++; }
    return st;
}

inline void printStats(const DiffStats& s) {
    std::printf("    trades=%ld rested=%ld done=%ld refills=%ld triggered=%ld modified=%ld uncross=%ld auctionTrades=%ld "
                "fokRejects=%ld auctionRejects=%ld cancelled=%ld\n",
                s.kinds[(int)EvKind::Trade], s.kinds[(int)EvKind::Rested], s.kinds[(int)EvKind::Done],
                s.kinds[(int)EvKind::Refill], s.kinds[(int)EvKind::Triggered], s.kinds[(int)EvKind::Modified],
                s.kinds[(int)EvKind::Uncross], s.uncrossTrades, s.fokRejects, s.auctionRejects, s.cancelled);
}

}  // namespace th

