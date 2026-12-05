#include "engine/sim/simulation.hpp"

#include <algorithm>

namespace es {

namespace {
constexpr uint64_t kNever = UINT64_MAX;
constexpr size_t kTradeScanLimit = 200'000;  // recentTrades() looks back at most this many events
}  // namespace

// ---- control ------------------------------------------------------------------------------------

bool Simulation::load(int scenarioId) {
    Scenario sc = makeScenario(scenarioId);
    if (sc.name.empty()) return false;
    scenario_ = std::move(sc);
    const ExchangeConfig& cfg = scenario_.config;
    ex_ = std::make_unique<Exchange>(cfg);
    rng_ = Rng(scenario_.seed);
    bots_.clear();
    wake_ = IndexedHeap<uint64_t>();
    injections_.clear();
    nextInjection_ = 0;
    accounts_.clear();
    human_ = 0;
    syms_.clear();
    syms_.resize(cfg.symbols);
    for (auto& s : syms_) s.lastStatus = cfg.startInAuction ? SymbolStatus::Auction : SymbolStatus::Open;
    movers_ = IndexedHeap<int64_t, std::greater<int64_t>>(cfg.symbols);
    board_ = OrderStatTree();
    timeTravel_.reset(cfg.symbols, cfg.maxTicks);
    ex_->setDepthObserver(&timeTravel_);
    ingested_ = 0;
    trades_ = cancels_ = rejects_ = 0;
    trace_.clear();
    scenario_.setup(*this);
    std::stable_sort(injections_.begin(), injections_.end(), [](const Injection& a, const Injection& b) { return a.atNs < b.atNs; });
    ingest();
    return true;
}

uint64_t Simulation::nextActionNs() const {
    uint64_t t = wake_.empty() ? kNever : wake_.key(wake_.top());
    if (nextInjection_ < injections_.size()) t = std::min(t, injections_[nextInjection_].atNs);
    return t;
}

void Simulation::advanceTo(uint64_t t) {
    if (t > ex_->nowNs()) ex_->advanceTime(t - ex_->nowNs());
}

bool Simulation::step() {
    uint64_t t = nextActionNs();
    if (t == kNever) return false;
    beginTrace();
    advanceTo(t);
    if (nextInjection_ < injections_.size() && injections_[nextInjection_].atNs <= t) {
        injections_[nextInjection_++].fn(*ex_);  // scripted events win ties with bots
    } else {
        size_t b = wake_.top();
        uint64_t sleep = bots_[b]->act(*ex_, rng_);
        wake_.set(b, t + std::max<uint64_t>(sleep, 1));
    }
    endTrace();
    ingest();
    return true;
}

void Simulation::run(uint64_t simNs) {
    uint64_t target = ex_->nowNs() + simNs;
    while (nextActionNs() <= target) step();
    advanceTo(target);
    ingest();
}

void Simulation::beginTrace() {
    if (!tracing_) return;
    trace_.clear();
    gTraceSink = &trace_;
}
void Simulation::endTrace() { gTraceSink = nullptr; }

// ---- human player --------------------------------------------------------------------------------

SubmitResult Simulation::placeHumanOrder(OrderRequest r) {
    r.account = human_;
    beginTrace();
    SubmitResult res = ex_->submit(r);
    endTrace();
    ingest();
    return res;
}

Reason Simulation::cancelHumanOrder(uint64_t orderId) {
    beginTrace();
    Reason r = ex_->cancel(human_, orderId);
    endTrace();
    ingest();
    return r;
}

// ---- scenario building ---------------------------------------------------------------------------

uint32_t Simulation::addAccount(std::string name, int64_t cash, int64_t sharesPerSymbol, bool human) {
    uint32_t id = ex_->openAccount(cash, sharesPerSymbol);
    int64_t eq = cash;
    for (auto& s : scenario_.symbols) eq += sharesPerSymbol * s.refPrice;
    accounts_.push_back(AccountInfo{std::move(name), human, eq});
    board_.set(id, 0);
    if (human) human_ = id;
    return id;
}

void Simulation::addBot(std::unique_ptr<Bot> b) {
    size_t idx = bots_.size();
    wake_.set(idx, ex_->nowNs() + b->firstWake(rng_));
    bots_.push_back(std::move(b));
}

void Simulation::schedule(uint64_t atNs, std::function<void(Exchange&)> fn) { injections_.push_back({atNs, std::move(fn)}); }

// ---- analytics -------------------------------------------------------------------------------------

int32_t Simulation::markPrice(uint32_t sym) const {
    const OrderBook& b = ex_->book(sym);
    return b.hasLastPrice() ? b.lastPrice() : scenario_.symbols[sym].refPrice;
}

int64_t Simulation::equity(uint32_t acct) const {
    const Account& a = ex_->account(acct);
    int64_t e = a.cash;
    for (uint32_t s = 0; s < ex_->symbolCount(); ++s) e += a.shares[s] * markPrice(s);
    return e;
}

// Prices moved, so every account's mark-to-market P&L may have changed: O(A log A) per action
// with trades (A ~ 40 accounts).
void Simulation::refreshLeaderboard() {
    for (uint32_t i = 0; i < accounts_.size(); ++i) board_.set(i, equity(i) - accounts_[i].startEquity);
}

void Simulation::ingest() {
    const std::vector<LogEvent>& ev = ex_->log().events();
    bool pricesMoved = false;
    for (; ingested_ < ev.size(); ++ingested_) {
        const LogEvent& e = ev[ingested_];
        switch ((EvKind)e.kind) {
            case EvKind::Trade: {
                ++trades_;
                SymState& s = syms_[e.symbol];
                size_t b = e.timeNs / candleNs_;
                Candle c = b < s.candles.size() ? s.candles.at(b) : Candle{};
                c.addTrade(e.price, e.qty);
                if ((Side)e.side == Side::None) c.flags |= Candle::kAuction;
                s.candles.set(b, c);
                int32_t ref = scenario_.symbols[e.symbol].refPrice;
                int64_t bps = (int64_t)(e.price - ref) * 10000 / ref;
                movers_.set(e.symbol, bps < 0 ? -bps : bps);
                pricesMoved = true;
                break;
            }
            case EvKind::Done:
                cancels_ += e.reason == (uint8_t)Reason::Cancelled;
                break;
            case EvKind::Rejected: ++rejects_; break;
            case EvKind::Status: {  // shade the candles a halt covered once it is over
                SymState& s = syms_[e.symbol];
                SymbolStatus st = (SymbolStatus)e.aux;
                size_t b = e.timeNs / candleNs_;
                if (st == SymbolStatus::Halted) {
                    s.haltStartBucket = b;
                } else if (s.lastStatus == SymbolStatus::Halted) {
                    for (size_t i = s.haltStartBucket; i <= b; ++i) {
                        Candle c = i < s.candles.size() ? s.candles.at(i) : Candle{};
                        c.flags |= Candle::kHalted;
                        s.candles.set(i, c);
                    }
                }
                s.lastStatus = st;
                break;
            }
            default: break;
        }
    }
    if (pricesMoved) refreshLeaderboard();
}

// ---- snapshots ---------------------------------------------------------------------------------------

BookView Simulation::book(uint32_t sym, size_t levels) const {
    BookView v;
    const OrderBook& b = ex_->book(sym);
    v.symbol = sym;
    v.status = ex_->status(sym);
    v.last = b.hasLastPrice() ? b.lastPrice() : 0;
    v.bestBid = b.bestBid();
    v.bestAsk = b.bestAsk();
    auto add = [&](std::vector<LevelView>& out, const auto* L) {
        LevelView lv{L->priceTicks, L->totalQty, (uint32_t)L->orders.size(), 0};
        for (const Order* o = L->orders.front(); o; o = o->next)
            if (o->account == human_) lv.humanQty += o->visibleQty;
        out.push_back(lv);
    };
    const auto& bids = b.levels(Side::Buy);
    for (auto* L = bids.max(); L && v.bids.size() < levels; L = bids.prev(L)) add(v.bids, L);
    const auto& asks = b.levels(Side::Sell);
    for (auto* L = asks.min(); L && v.asks.size() < levels; L = asks.next(L)) add(v.asks, L);
    return v;
}

std::vector<TradeView> Simulation::recentTrades(size_t maxN, int symbol) const {
    std::vector<TradeView> out;
    const std::vector<LogEvent>& ev = ex_->log().events();
    for (size_t i = ev.size(), scanned = 0; i-- > 0 && out.size() < maxN && scanned < kTradeScanLimit; ++scanned) {
        const LogEvent& e = ev[i];
        if (e.kind != (uint8_t)EvKind::Trade || (symbol >= 0 && e.symbol != (uint32_t)symbol)) continue;
        out.push_back(TradeView{e.seq, e.timeNs, e.symbol, e.price, e.qty, (Side)e.side, e.account, (uint32_t)e.aux, e.id, e.otherId});
    }
    return out;
}

std::vector<CandleView> Simulation::candles(uint32_t sym, size_t from, size_t count) const {
    std::vector<CandleView> out;
    const SegmentTree<Candle>& st = syms_[sym].candles;
    for (size_t i = from; i < st.size() && i - from < count; ++i) out.push_back({i * candleNs_, st.at(i)});
    return out;
}

Candle Simulation::rangeQuery(uint32_t sym, size_t fromBucket, size_t toBucket) const {
    return syms_[sym].candles.query(fromBucket, toBucket);
}

std::vector<MoverView> Simulation::movers(size_t n) const {
    std::vector<MoverView> out;
    for (uint32_t s : movers_.topK(n)) {
        int32_t px = markPrice(s), ref = scenario_.symbols[s].refPrice;
        out.push_back({s, px, ref, (int32_t)((int64_t)(px - ref) * 10000 / ref)});
    }
    return out;
}

std::vector<LeaderView> Simulation::leaderboard(size_t n) const {
    std::vector<LeaderView> out;
    for (uint32_t k = 1; k <= board_.size() && out.size() < n; ++k) {
        uint32_t id = board_.kth(k);
        out.push_back({k, id, board_.score(id), equity(id), accounts_[id].name, accounts_[id].human});
    }
    return out;
}

uint32_t Simulation::humanRank() const { return board_.contains(human_) ? board_.rank(human_) : 0; }

StatusView Simulation::status(uint32_t sym) const {
    StatusView v{sym, ex_->status(sym), 0, 0, 0, 0};
    if (v.status == SymbolStatus::Halted) {
        v.haltEndsAtNs = ex_->haltEndsAt(sym);
        v.haltRemainingNs = v.haltEndsAtNs > ex_->nowNs() ? v.haltEndsAtNs - ex_->nowNs() : 0;
    }
    const CircuitBreaker& br = ex_->breaker(sym);
    if (!br.empty()) { v.windowMin = br.windowMin(); v.windowMax = br.windowMax(); }
    return v;
}

// Demand/supply step curves from the total-depth Fenwick trees (suffix / prefix sums), evaluated at
// every resting price of either side; if there are more than maxPoints, the window around the
// indicative clearing price (or the touch) is kept.
AuctionView Simulation::auction(uint32_t sym, size_t maxPoints) const {
    AuctionView v;
    const OrderBook& b = ex_->book(sym);
    v.inAuction = b.inAuction();
    v.indicative = b.indicativeUncross();
    std::vector<int32_t> prices;
    const auto& bids = b.levels(Side::Buy);
    const auto& asks = b.levels(Side::Sell);
    auto* x = bids.min();
    auto* y = asks.min();
    while (x || y) {  // merge two ascending sequences, dropping duplicates
        int32_t p = !y || (x && x->priceTicks <= y->priceTicks) ? x->priceTicks : y->priceTicks;
        if (x && x->priceTicks == p) x = bids.next(x);
        if (y && y->priceTicks == p) y = asks.next(y);
        prices.push_back(p);
    }
    if (prices.size() > maxPoints) {
        int32_t centre = v.indicative.price ? v.indicative.price : (b.bestBid() ? b.bestBid() : b.bestAsk());
        size_t c = std::lower_bound(prices.begin(), prices.end(), centre) - prices.begin();
        size_t lo = c > maxPoints / 2 ? c - maxPoints / 2 : 0;
        lo = std::min(lo, prices.size() - maxPoints);
        prices = std::vector<int32_t>(prices.begin() + lo, prices.begin() + lo + maxPoints);
    }
    for (int32_t p : prices)
        v.curve.push_back({p, (uint64_t)b.totalDepth(Side::Buy).suffix(p), (uint64_t)b.totalDepth(Side::Sell).prefix(p)});
    return v;
}

DepthView Simulation::depthAt(uint32_t sym, uint64_t seq, size_t levels) {
    DepthView v;
    const std::vector<LogEvent>& ev = ex_->log().events();
    if (ev.empty()) return v;
    v.seq = std::min<uint64_t>(seq, ev.size() - 1);
    v.timeNs = ev[v.seq].timeNs;
    if (timeTravel_.levels(sym, Side::Buy, v.seq, levels, v.bids)) {
        timeTravel_.levels(sym, Side::Sell, v.seq, levels, v.asks);
        return v;
    }
    // Older than the retained history: replay the command log into a scratch exchange up to the
    // command that produced event seq (spec 5.8's fallback; O(commands), state at that command's end).
    v.fromReplay = true;
    Exchange re(scenario_.config);
    for (const Command& c : ex_->commands()) {
        if (re.log().size() > v.seq) break;
        re.apply(c);
    }
    const OrderBook& b = re.book(sym);
    const auto& bids = b.levels(Side::Buy);
    for (auto* L = bids.max(); L && v.bids.size() < levels; L = bids.prev(L)) v.bids.push_back({L->priceTicks, (int64_t)L->totalQty});
    const auto& asks = b.levels(Side::Sell);
    for (auto* L = asks.min(); L && v.asks.size() < levels; L = asks.next(L)) v.asks.push_back({L->priceTicks, (int64_t)L->totalQty});
    return v;
}

uint64_t Simulation::seqAtTime(uint64_t ns) const {
    const std::vector<LogEvent>& ev = ex_->log().events();
    auto it = std::upper_bound(ev.begin(), ev.end(), ns, [](uint64_t t, const LogEvent& e) { return t < e.timeNs; });
    return it == ev.begin() ? 0 : (uint64_t)(it - ev.begin() - 1);
}

EngineStats Simulation::stats() const {
    EngineStats s{};
    s.nowNs = ex_->nowNs();
    s.commands = ex_->commands().size();
    s.events = ex_->log().size();
    s.trades = trades_;
    s.cancels = cancels_;
    s.rejects = rejects_;
    for (uint32_t i = 0; i < ex_->symbolCount(); ++i) {
        const OrderBook& b = ex_->book(i);
        s.stopOrders += b.stopCount();
        s.restingOrders += b.orderCount() - b.stopCount();
        s.bidTreeHeight.push_back(b.levels(Side::Buy).height());
        s.askTreeHeight.push_back(b.levels(Side::Sell).height());
    }
    s.accounts = (uint32_t)accounts_.size();
    s.bots = (uint32_t)bots_.size();
    s.timeTravelVersions = timeTravel_.versionCount();
    s.timeTravelNodes = timeTravel_.nodes();
    s.timeTravelOldestSeq = timeTravel_.oldestSeq();
    return s;
}

}  // namespace es
