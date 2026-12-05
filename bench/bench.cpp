// Phase-9 benchmark harness (native, Release). Not part of the engine: it may read clocks.
//
// Every workload is a pre-generated message stream (generated once against an RB-tree book so
// that every cancel targets an order that is live at that moment; all level containers behave
// identically, which the differential tests prove). Each (workload, structure) pair is then run
// ROUNDS times on a fresh book:
//   timed pass:      rdtsc around every message -> p50 / p99 / p99.9 in ns
//   throughput pass: no per-message timing, wall time for the whole stream -> msgs/s
// and the median over rounds is reported. Prefill messages (building the initial book) are
// applied untimed.
//
// Why rdtsc and not steady_clock per op: on Windows steady_clock is QueryPerformanceCounter with
// 100 ns resolution, coarser than a typical operation. The TSC is calibrated against
// steady_clock once at start-up. The timer pair itself costs ~10-20 ns and is included.
//
// Usage: es_bench [--smoke] [--out file.json]   (es_bench_nopool: same, object pool replaced
// by new/delete via ES_NO_POOL; it runs only the RB-tree uniform and cancel-heavy workloads.)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <x86intrin.h>
#include <cpuid.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#endif

#include "engine/book/order_book.hpp"
#include "engine/sim/rng.hpp"

using namespace es;

namespace {

enum Kind : uint8_t { BuyLimit, SellLimit, BuyMarket, SellMarket, CancelMsg };
struct Msg { uint64_t id; int32_t price; uint32_t qty; uint8_t kind; };

struct Workload {
    std::string name, description;
    int32_t maxTicks;
    size_t prefill = 0;  // first `prefill` messages build the initial book, untimed
    std::vector<Msg> msgs;
};

template <class Book>
inline void apply(Book& b, const Msg& m) {
    if (m.kind == CancelMsg) { b.cancel(m.id); return; }
    OrderSpec s;
    s.id = m.id;
    s.side = (m.kind & 1) ? Side::Sell : Side::Buy;
    s.type = m.kind >= BuyMarket ? OrderType::Market : OrderType::Limit;
    s.price = m.price;
    s.qty = m.qty;
    b.submit(s);
}

// Builds a stream while applying it to a reference RB-tree book, so the generator can look at
// the book (best prices, depth) and only cancel orders that are still live.
struct Gen {
    OrderBookT<RbTree<RbLevel>> book;
    Rng rng;
    std::vector<uint64_t> live;  // may contain filled ids; they are dropped lazily
    uint64_t nextId = 1;
    std::vector<Msg> out;
    Gen(int32_t maxTicks, uint64_t seed) : book(maxTicks, nullptr), rng(seed) {}

    void push(const Msg& m) { apply(book, m); out.push_back(m); }
    ~Gen() {  // shape of the final book, for the notes
        std::fprintf(stderr, "  [gen] final book: %zu orders, %zu bid / %zu ask levels\n", book.orderCount(),
                     book.levels(Side::Buy).size(), book.levels(Side::Sell).size());
    }
    void limit(Side s, int32_t px, uint32_t q) {
        uint64_t id = nextId++;
        push({id, px, q, s == Side::Buy ? BuyLimit : SellLimit});
        if (book.find(id)) live.push_back(id);
    }
    void market(Side s, uint32_t q) { push({nextId++, 0, q, s == Side::Buy ? BuyMarket : SellMarket}); }
    bool cancelRandom() {
        while (!live.empty()) {
            size_t i = rng.below(live.size());
            uint64_t id = live[i];
            live[i] = live.back();
            live.pop_back();
            if (book.find(id)) { push({id, 0, 0, CancelMsg}); return true; }
        }
        return false;
    }
    // Passive (non-crossing) limit at distance d from the touch-side reference mid.
    void passive(Side s, int32_t mid, int32_t d, uint32_t q) { limit(s, s == Side::Buy ? mid - d : mid + d, q); }
    Side side() { return rng.chance(50) ? Side::Buy : Side::Sell; }
};

Workload uniform(size_t n) {
    Gen g(4096, 11);
    int32_t mid = 2048;
    const size_t pre = 50'000;
    size_t cancels = 0;
    while (g.out.size() < pre + n) {
        if (g.rng.chance(1)) mid = std::clamp<int32_t>(mid + (int32_t)g.rng.range(-1, 1), 100, 4000);
        // Cancels hold the book near 5,000 resting orders (more cancels when it is above that).
        if (g.rng.chance(g.book.orderCount() > 5000 ? 50 : 20) && g.cancelRandom()) { ++cancels; continue; }
        g.passive(g.side(), mid, (int32_t)g.rng.range(-5, 20), (uint32_t)g.rng.range(1, 100));  // d <= 0 crosses
    }
    return {"uniform", "Random limit orders 5 ticks through to 20 ticks behind a slowly drifting mid (about 1 in 4 "
            "crosses and trades) plus random cancels (" + std::to_string(cancels * 100 / g.out.size()) + "% of messages) that "
            "hold the book near 5,000 resting orders. " + std::to_string(n) + " messages.", 4096, pre, std::move(g.out)};
}

Workload cancelHeavy(size_t n) {
    Gen g(4096, 22);
    const int32_t mid = 2048;
    // Prefill so that 80% cancels / 20% new drains the book to ~empty by the end: P = 0.6 n.
    const size_t pre = n * 6 / 10;
    while (g.out.size() < pre) g.passive(g.side(), mid, (int32_t)g.rng.range(1, 50), (uint32_t)g.rng.range(1, 100));
    while (g.out.size() < pre + n) {
        if (g.rng.chance(80) && g.cancelRandom()) continue;
        g.passive(g.side(), mid, (int32_t)g.rng.range(1, 50), (uint32_t)g.rng.range(1, 100));
    }
    return {"cancel_heavy", "80% cancels of random live orders, 20% new passive limits within 50 ticks of the mid; "
            "starts from a prefilled book of " + std::to_string(pre) + " orders that drains as it runs. " +
            std::to_string(n) + " messages.", 4096, pre, std::move(g.out)};
}

Workload bursty(size_t n) {
    Gen g(4096, 33);
    int32_t mid = 2048;
    const size_t pre = 20'000;
    while (g.out.size() < pre) g.passive(g.side(), mid, (int32_t)g.rng.range(1, 100), (uint32_t)g.rng.range(1, 100));
    while (g.out.size() < pre + n) {
        for (int i = 0; i < 2000; ++i) {  // quiet: passive adds and cancels
            if (g.rng.chance(40) && g.cancelRandom()) continue;
            g.passive(g.side(), mid, (int32_t)g.rng.range(1, 100), (uint32_t)g.rng.range(1, 100));
        }
        // Burst: three market orders, each eating 30-60% of one side's visible depth.
        Side s = mid > 3500 ? Side::Sell : mid < 600 ? Side::Buy : g.side();
        for (int k = 0; k < 3; ++k) {
            int64_t depth = g.book.visibleDepth(opposite(s)).total();
            if (depth > 0) g.market(s, (uint32_t)std::max<int64_t>(1, depth * g.rng.range(30, 60) / 100));
        }
        if (g.book.bestBid() && g.book.bestAsk()) mid = (g.book.bestBid() + g.book.bestAsk()) / 2;
    }
    return {"bursty", "Quiet phases of 2,000 passive adds/cancels within 100 ticks of the mid, then 3 market orders "
            "that each sweep 30-60% of one side (dozens of levels); the mid follows the sweep. " +
            std::to_string(n) + " messages.", 4096, pre, std::move(g.out)};
}

Workload wideBook(size_t n) {
    Gen g(65536, 44);
    const int32_t mid = 32768;
    const size_t pre = 50'000;
    auto dist = [&] { return (int32_t)g.rng.range(1, 20'000); };
    while (g.out.size() < pre) g.passive(g.side(), mid, dist(), (uint32_t)g.rng.range(1, 100));
    while (g.out.size() < pre + n) {
        uint32_t r = (uint32_t)g.rng.below(100);
        if (r < 45 && g.cancelRandom()) continue;
        if (r < 90) { g.passive(g.side(), mid, dist(), (uint32_t)g.rng.range(1, 100)); continue; }
        Side s = g.side();  // aggressive limit a few ticks through the touch (sparse levels: 1-3 levels swept)
        int32_t touch = s == Side::Buy ? g.book.bestAsk() : g.book.bestBid();
        if (!touch) continue;
        g.limit(s, s == Side::Buy ? touch + (int32_t)g.rng.range(0, 5) : touch - (int32_t)g.rng.range(0, 5),
                (uint32_t)g.rng.range(1, 150));
    }
    return {"wide_book", "Prices spread over 20,000 ticks each side (~9,000 populated levels per side, "
            "1-2 orders per level): 45% passive adds, 45% cancels, 10% aggressive limits; levels are created and deleted "
            "constantly. " + std::to_string(n) + " messages.", 65536, pre, std::move(g.out)};
}

// ---- timing ----------------------------------------------------------------------------------
double gNsPerTick = 0, gTimerNs = 0;

void calibrate() {
    using C = std::chrono::steady_clock;
    auto t0 = C::now();
    uint64_t c0 = __rdtsc();
    while (C::now() - t0 < std::chrono::milliseconds(200)) {}
    uint64_t c1 = __rdtsc();
    double ns = (double)std::chrono::duration_cast<std::chrono::nanoseconds>(C::now() - t0).count();
    gNsPerTick = ns / (double)(c1 - c0);
}

struct Result { double p50, p99, p999, throughput; };

double pct(std::vector<uint32_t>& v, double q) {
    size_t k = std::min(v.size() - 1, (size_t)(q * (double)v.size()));
    std::nth_element(v.begin(), v.begin() + (ptrdiff_t)k, v.end());
    return v[k] * gNsPerTick;
}

double median(std::vector<double> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; }

// Runs `op(i)` for i in [0, n): `rounds` timed passes + `rounds` throughput passes; `setup()`
// builds fresh state before each pass and returns it to op.
template <class Setup, class Op>
Result measure(size_t n, int rounds, Setup setup, Op op) {
    std::vector<double> p50, p99, p999, tput;
    std::vector<uint32_t> lat(n);
    for (int r = 0; r < rounds; ++r) {
        {
            auto st = setup();
            for (size_t i = 0; i < n; ++i) {
                uint64_t a = __rdtsc();
                op(*st, i);
                uint64_t b = __rdtsc();
                lat[i] = (uint32_t)std::min<uint64_t>(b - a, UINT32_MAX);
            }
        }
        p50.push_back(pct(lat, 0.50));
        p99.push_back(pct(lat, 0.99));
        p999.push_back(pct(lat, 0.999));
        {
            auto st = setup();
            auto t0 = std::chrono::steady_clock::now();
            for (size_t i = 0; i < n; ++i) op(*st, i);
            double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            tput.push_back((double)n / s);
        }
    }
    return {median(p50), median(p99), median(p999), median(tput)};
}

template <class Levels>
Result runBook(const Workload& w, int rounds) {
    using Book = OrderBookT<Levels>;
    auto setup = [&] {
        auto b = std::make_unique<Book>(w.maxTicks, nullptr);
        for (size_t i = 0; i < w.prefill; ++i) apply(*b, w.msgs[i]);
        return b;
    };
    return measure(w.msgs.size() - w.prefill, rounds, setup, [&](Book& b, size_t i) { apply(b, w.msgs[w.prefill + i]); });
}

// FOK availability for a buy of q at limit px: Fenwick prefix vs walking ask levels from the best.
struct FokQuery { int32_t limit; uint32_t qty; };
volatile uint64_t gSink;

template <class Book>
std::pair<Result, Result> runFok(const Workload& w, int32_t maxDistance, size_t nq, int rounds) {
    Book book(w.maxTicks, nullptr);
    for (const Msg& m : w.msgs) apply(book, m);
    Rng rng(55);
    std::vector<FokQuery> qs(nq);
    for (auto& q : qs)  // half small fillable orders, half "fat finger" orders that can never fill
        q = {book.bestAsk() + (int32_t)rng.range(0, maxDistance), rng.chance(50) ? (uint32_t)rng.range(1, 500) : 1'000'000'000u};
    struct Ref { Book* b; };
    auto setup = [&] { return std::make_unique<Ref>(Ref{&book}); };
    Result fen = measure(nq, rounds, setup, [&](Ref& r, size_t i) {
        gSink = (uint64_t)r.b->visibleDepth(Side::Sell).prefix(qs[i].limit) >= qs[i].qty;
    });
    Result walk = measure(nq, rounds, setup, [&](Ref& r, size_t i) {
        const auto& asks = r.b->levels(Side::Sell);
        uint64_t sum = 0;
        for (auto* L = asks.min(); L && L->priceTicks <= qs[i].limit && sum < qs[i].qty; L = asks.next(L)) sum += L->totalQty;
        gSink = sum >= qs[i].qty;
    });
    return {fen, walk};
}

std::string cpuName() {
    unsigned r[12] = {};
    for (unsigned i = 0; i < 3; ++i) __get_cpuid(0x80000002 + i, &r[4 * i], &r[4 * i + 1], &r[4 * i + 2], &r[4 * i + 3]);
    std::string s(reinterpret_cast<const char*>(r), 48);
    s = s.c_str();
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

// Hybrid CPUs (P + E cores): keep the benchmark on performance cores so runs are comparable.
void pinToPerformanceCores() {
#ifdef _WIN32
    ULONG len = 0;
    GetSystemCpuSetInformation(nullptr, 0, &len, GetCurrentProcess(), 0);
    std::vector<char> buf(len);
    auto* base = reinterpret_cast<SYSTEM_CPU_SET_INFORMATION*>(buf.data());
    if (!GetSystemCpuSetInformation(base, len, &len, GetCurrentProcess(), 0)) return;
    BYTE best = 0;
    std::vector<ULONG> ids;
    for (int pass = 0; pass < 2; ++pass)
        for (char* p = buf.data(); p < buf.data() + len; p += reinterpret_cast<SYSTEM_CPU_SET_INFORMATION*>(p)->Size) {
            auto& c = reinterpret_cast<SYSTEM_CPU_SET_INFORMATION*>(p)->CpuSet;
            if (pass == 0) best = std::max(best, c.EfficiencyClass);
            else if (c.EfficiencyClass == best) ids.push_back(c.Id);
        }
    SetThreadSelectedCpuSets(GetCurrentThread(), ids.data(), (ULONG)ids.size());
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
#endif
}

struct Entry { std::string workload, description, structure; Result r; };

void writeJson(const char* path, const std::vector<Entry>& es) {
    FILE* f = std::fopen(path, "w");
    if (!f) { std::perror(path); std::exit(1); }
    std::fprintf(f, "{\n  \"machine\": \"%s, %s\",\n  \"tsc_ns_per_tick\": %.6f,\n  \"timer_pair_ns\": %.1f,\n  \"workloads\": [\n", cpuName().c_str(),
                 "g++ " __VERSION__ " -O3 (CMake Release)", gNsPerTick, gTimerNs);
    for (size_t i = 0; i < es.size();) {
        size_t j = i;
        std::fprintf(f, "    {\"name\": \"%s\", \"description\": \"%s\", \"structures\": [\n", es[i].workload.c_str(), es[i].description.c_str());
        for (; j < es.size() && es[j].workload == es[i].workload; ++j)
            std::fprintf(f, "      {\"name\": \"%s\", \"p50\": %.1f, \"p99\": %.1f, \"p999\": %.1f, \"throughput\": %.0f}%s\n",
                         es[j].structure.c_str(), es[j].r.p50, es[j].r.p99, es[j].r.p999, es[j].r.throughput,
                         j + 1 < es.size() && es[j + 1].workload == es[i].workload ? "," : "");
        std::fprintf(f, "    ]}%s\n", j < es.size() ? "," : "");
        i = j;
    }
    std::fprintf(f, "  ]\n}\n");
    std::fclose(f);
}

}  // namespace

int main(int argc, char** argv) {
    bool smoke = false;
    const char* out = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--smoke")) smoke = true;
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    pinToPerformanceCores();
    calibrate();
    const size_t scale = smoke ? 1000 : 1;  // --smoke: same code paths, 1/1000 of the messages
    const int rounds = smoke ? 1 : 3;
#if defined(ES_NO_POOL)
    const bool noPool = true;
#else
    const bool noPool = false;
#endif
    {  // cost of the timer pair itself (included in every per-op number)
        struct Nothing {};
        gTimerNs = measure(1'000'000, 1, [] { return std::make_unique<Nothing>(); }, [](Nothing&, size_t) {}).p50;
    }
    std::fprintf(stderr, "cpu: %s, tsc %.4f ns/tick, timer pair p50 %.1f ns, rounds %d%s\n", cpuName().c_str(), gNsPerTick,
                 gTimerNs, rounds, noPool ? ", NO POOL" : "");

    std::vector<Entry> results;
    auto add = [&](const Workload& w, const char* structure, Result r) {
        std::fprintf(stderr, "  %-14s %-11s p50 %7.1f  p99 %8.1f  p99.9 %9.1f ns  %6.2f M msgs/s\n", w.name.c_str(), structure,
                     r.p50, r.p99, r.p999, r.throughput / 1e6);
        results.push_back({w.name, w.description, structure, r});
    };
    std::vector<Workload (*)(size_t)> makers = {uniform, cancelHeavy, bursty, wideBook};
    std::vector<size_t> sizes = {4'000'000, 2'000'000, 3'000'000, 3'000'000};
    for (size_t k = 0; k < makers.size(); ++k) {
        if (noPool && k > 1) break;  // the pool comparison uses uniform + cancel-heavy only
        Workload w = makers[k](sizes[k] / scale);
        std::fprintf(stderr, "%s: %zu messages (+%zu prefill)\n", w.name.c_str(), w.msgs.size() - w.prefill, w.prefill);
        add(w, noPool ? "new_delete" : "rb_tree", runBook<RbTree<RbLevel>>(w, rounds));
        if (noPool) continue;
        add(w, "skip_list", runBook<SkipList<SkipLevel>>(w, rounds));
        add(w, "flat_array", runBook<FlatLevels<FlatLevel>>(w, rounds));
        if (k == 0 || k == 3) {  // FOK check on the narrow (uniform) and the wide book
            auto [fen, walk] = runFok<OrderBookT<RbTree<RbLevel>>>(w, k == 0 ? 20 : 2000, 1'000'000 / scale, rounds);
            Workload f{k == 0 ? "fok_narrow" : "fok_wide", "", w.maxTicks, 0, {}};
            f.description = std::string("FOK availability check for a buy, on the final ") + w.name + " book: Fenwick prefix(limit) "
                            "vs walking ask levels from the best until the limit or the quantity is reached; half the queries "
                            "are small (fillable), half are fat-finger sized (never fillable, the walk visits every level up to "
                            "the limit, which is up to " + (k == 0 ? "20" : "2,000") + " ticks past the best ask). 1,000,000 queries.";
            add(f, "fenwick", fen);
            add(f, "level_walk", walk);
        }
    }
    if (out) writeJson(out, results);
    return 0;
}
