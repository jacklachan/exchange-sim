#include "engine/market/exchange.hpp"

namespace es {

Exchange::Exchange(const ExchangeConfig& cfg) : cfg_(cfg), totalShares_(cfg.symbols, 0) {
    syms_.reserve(cfg.symbols);
    for (uint32_t s = 0; s < cfg.symbols; ++s) {
        syms_.push_back(SymbolState{std::make_unique<OrderBook>(cfg.maxTicks, static_cast<BookListener*>(this)),
                                    CircuitBreaker(cfg.breakerWindowNs, cfg.breakerBps)});
        syms_[s].book->setTraceSymbol(s);
        if (cfg.startInAuction) {
            syms_[s].status = SymbolStatus::Auction;
            syms_[s].book->beginAuction();
        }
    }
}

// ---- logging helpers ------------------------------------------------------------------------

void Exchange::record(const Command& c) { commands_.push_back(c); }

void Exchange::logEvent(EvKind k, uint32_t sym, uint32_t account, Side side, Reason r, uint64_t id, int32_t px,
                        uint32_t qty, int32_t aux, uint8_t type, uint64_t other) {
    LogEvent e{};
    e.timeNs = clock_.nowNs;
    e.id = id;
    e.otherId = other;
    e.account = account;
    e.symbol = sym;
    e.price = px;
    e.qty = qty;
    e.aux = aux;
    e.kind = (uint8_t)k;
    e.side = (uint8_t)side;
    e.reason = (uint8_t)r;
    e.type = type;
    log_.append(e);
}

void Exchange::reject(const OrderRequest& r, Reason why) {
    logEvent(EvKind::Rejected, r.symbol, r.account, r.side, why, 0, r.price, r.qty, r.stopPrice,
             (uint8_t)((uint8_t)r.type | ((uint8_t)r.tif << 4)));
}

void Exchange::setStatus(uint32_t sym, SymbolStatus s) {
    syms_[sym].status = s;
    logEvent(EvKind::Status, sym, 0, Side::None, Reason::None, 0, 0, 0, (int32_t)s);
}

void Exchange::maybeCheck() {
    if constexpr (kInvariants) {
        if (cfg_.invariantEvery && commands_.size() % cfg_.invariantEvery == 0) {
            const char* bad = checkInvariants();
            if (bad) assertFail(bad, __FILE__, __LINE__);
        }
    }
}

// ---- commands -------------------------------------------------------------------------------

uint32_t Exchange::openAccount(int64_t cash, int64_t sharesPerSymbol) {
    Command c{};
    c.type = (uint8_t)CmdType::OpenAccount;
    c.value = cash;
    c.value2 = sharesPerSymbol;
    record(c);
    ES_ASSERT(cash >= 0 && sharesPerSymbol >= 0);
    Account a;
    a.cash = cash;
    a.shares.assign(cfg_.symbols, sharesPerSymbol);
    a.reservedShares.assign(cfg_.symbols, 0);
    accounts_.push_back(std::move(a));
    totalCash_ += cash;
    for (auto& t : totalShares_) t += sharesPerSymbol;
    uint32_t id = (uint32_t)accounts_.size() - 1;
    logEvent(EvKind::AccountOpened, 0, id, Side::None, Reason::None, (uint64_t)cash, 0, 0, 0, 0, (uint64_t)sharesPerSymbol);
    maybeCheck();
    return id;
}

SubmitResult Exchange::submit(const OrderRequest& r) {
    Command c{};
    c.type = (uint8_t)CmdType::Submit;
    c.side = (uint8_t)r.side;
    c.orderType = (uint8_t)r.type;
    c.tif = (uint8_t)r.tif;
    c.account = r.account;
    c.symbol = r.symbol;
    c.price = r.price;
    c.stopPrice = r.stopPrice;
    c.qty = r.qty;
    c.peak = r.peak;
    record(c);

    Reason why = validateRequest(r, GatewayLimits{cfg_.symbols, cfg_.maxTicks, cfg_.maxQty}, accounts_.size());
    if (why == Reason::None) {
        SymbolStatus st = syms_[r.symbol].status;
        bool immediate = r.type == OrderType::Market || r.tif != Tif::Gtc;
        if (st == SymbolStatus::Closed) why = Reason::MarketClosed;
        else if (st == SymbolStatus::Halted && immediate) why = Reason::Halted;
        else if (st == SymbolStatus::Auction && immediate) why = Reason::NotImmediateInAuction;
    }
    // Margin: reserve what the order could ever cost (buys) or deliver (sells).
    OrderMeta m{r.account, r.symbol, r.side, 0};
    int64_t needCash = 0;
    if (why == Reason::None) {
        Account& a = accounts_[r.account];
        if (r.side == Side::Buy) {
            if (r.type == OrderType::Limit || r.type == OrderType::StopLimit) m.resPrice = r.price;
            else if (r.type == OrderType::Market) m.resPrice = syms_[r.symbol].book->buySweepPrice(r.qty);
            // Stop-market buys reserve at trigger time (price unknown until then).
            needCash = (int64_t)r.qty * m.resPrice;
            if (a.availableCash() < needCash) why = Reason::InsufficientCash;
        } else if (a.availableShares(r.symbol) < (int64_t)r.qty) {
            why = Reason::InsufficientShares;
        }
    }
    if (why != Reason::None) {
        reject(r, why);
        maybeCheck();
        return {0, why};
    }
    Account& a = accounts_[r.account];
    if (r.side == Side::Buy) a.reservedCash += needCash;
    else a.reservedShares[r.symbol] += r.qty;

    uint64_t id = nextOrderId_++;
    metas_.insert(id, m);
    logEvent(EvKind::Accepted, r.symbol, r.account, r.side, Reason::None, id, r.price, r.qty, r.stopPrice,
             (uint8_t)((uint8_t)r.type | ((uint8_t)r.tif << 4)), r.peak);
    cur_ = r.symbol;
    syms_[r.symbol].book->submit(OrderSpec{id, r.account, r.side, r.type, r.tif, r.price, r.stopPrice, r.qty, r.peak});
    afterBookCall(r.symbol);
    maybeCheck();
    return {id, Reason::None};
}

Reason Exchange::cancel(uint32_t account, uint64_t orderId) {
    Command c{};
    c.type = (uint8_t)CmdType::Cancel;
    c.account = account;
    c.orderId = orderId;
    record(c);
    const OrderMeta* m = metas_.find(orderId);
    Reason why = !m ? Reason::UnknownOrder : m->account != account ? Reason::NotOwner : Reason::None;
    if (why != Reason::None) {
        logEvent(EvKind::Rejected, m ? m->symbol : 0, account, Side::None, why, orderId, 0, 0);
    } else {
        cur_ = m->symbol;
        syms_[cur_].book->cancel(orderId);  // emits Done/Cancelled, which releases the reservation
    }
    maybeCheck();
    return why;
}

Reason Exchange::modify(uint32_t account, uint64_t orderId, int32_t newPrice, uint32_t newQty) {
    Command c{};
    c.type = (uint8_t)CmdType::Modify;
    c.account = account;
    c.orderId = orderId;
    c.price = newPrice;
    c.qty = newQty;
    record(c);
    OrderMeta* m = metas_.find(orderId);
    Reason why = Reason::None;
    const Order* o = nullptr;
    if (!m) why = Reason::UnknownOrder;
    else if (m->account != account) why = Reason::NotOwner;
    else if (newQty == 0 || newQty > cfg_.maxQty) why = Reason::BadQty;
    else if (newPrice < 1 || newPrice > cfg_.maxTicks) why = Reason::BadPrice;
    else if (syms_[m->symbol].status == SymbolStatus::Closed) why = Reason::MarketClosed;
    else if (!(o = syms_[m->symbol].book->find(orderId))->level) why = Reason::StopNotModifiable;
    if (why == Reason::None) {  // re-check margin for the new size/price
        Account& a = accounts_[account];
        if (m->side == Side::Buy) {
            int64_t oldRes = (int64_t)o->qty * m->resPrice, newRes = (int64_t)newQty * newPrice;
            if (a.availableCash() + oldRes < newRes) why = Reason::InsufficientCash;
            else { a.reservedCash += newRes - oldRes; m->resPrice = newPrice; }
        } else {
            if (a.availableShares(m->symbol) + o->qty < newQty) why = Reason::InsufficientShares;
            else a.reservedShares[m->symbol] += (int64_t)newQty - o->qty;
        }
    }
    if (why != Reason::None) {
        logEvent(EvKind::Rejected, m ? m->symbol : 0, account, m ? m->side : Side::None, why, orderId, newPrice, newQty);
    } else {
        cur_ = m->symbol;
        syms_[cur_].book->modify(orderId, newPrice, newQty);
        afterBookCall(cur_);
    }
    maybeCheck();
    return why;
}

void Exchange::advanceTime(uint64_t dtNs) {
    Command c{};
    c.type = (uint8_t)CmdType::AdvanceTime;
    c.value = (int64_t)dtNs;
    record(c);
    uint64_t target = clock_.nowNs + dtNs;
    // Fire due halt reopenings in time order (ties: lowest symbol), each at its own timestamp.
    for (;;) {
        int due = -1;
        for (uint32_t s = 0; s < cfg_.symbols; ++s)
            if (syms_[s].status == SymbolStatus::Halted && syms_[s].haltEnd <= target &&
                (due < 0 || syms_[s].haltEnd < syms_[due].haltEnd))
                due = (int)s;
        if (due < 0) break;
        clock_.advanceTo(syms_[due].haltEnd);
        // Reopening call auction (spec 5.6 -> 5.5). The breaker window restarts from here,
        // otherwise the pre-halt prices would trip it again immediately.
        SymbolState& st = syms_[due];
        st.breaker.reset();
        st.status = SymbolStatus::Open;
        cur_ = (uint32_t)due;
        st.book->uncross();
        logEvent(EvKind::Status, (uint32_t)due, 0, Side::None, Reason::None, 0, 0, 0, (int32_t)SymbolStatus::Open);
        afterBookCall((uint32_t)due);
    }
    clock_.advanceTo(target);
    maybeCheck();
}

void Exchange::beginAuction(uint32_t sym) {
    Command c{};
    c.type = (uint8_t)CmdType::BeginAuction;
    c.symbol = sym;
    record(c);
    if (sym < cfg_.symbols && (syms_[sym].status == SymbolStatus::Open || syms_[sym].status == SymbolStatus::Closed)) {
        syms_[sym].book->beginAuction();
        setStatus(sym, SymbolStatus::Auction);
    }
    maybeCheck();
}

void Exchange::endAuction(uint32_t sym, bool closeAfter) {
    Command c{};
    c.type = (uint8_t)CmdType::EndAuction;
    c.symbol = sym;
    c.flag = closeAfter;
    record(c);
    if (sym < cfg_.symbols && syms_[sym].status == SymbolStatus::Auction) {
        SymbolState& st = syms_[sym];
        st.status = SymbolStatus::Open;  // so stops/breaker after the uncross behave as in open trading
        cur_ = sym;
        st.book->uncross();
        if (closeAfter) {
            st.tripped = false;
            st.book->beginAuction();  // closed: nothing matches until the next session's auction
            setStatus(sym, SymbolStatus::Closed);
        } else {
            logEvent(EvKind::Status, sym, 0, Side::None, Reason::None, 0, 0, 0, (int32_t)SymbolStatus::Open);
            afterBookCall(sym);
        }
    }
    maybeCheck();
}

void Exchange::apply(const Command& c) {
    switch ((CmdType)c.type) {
        case CmdType::OpenAccount: openAccount(c.value, c.value2); break;
        case CmdType::Submit:
            submit(OrderRequest{c.account, c.symbol, (Side)c.side, (OrderType)c.orderType, (Tif)c.tif, c.price,
                                c.stopPrice, c.qty, c.peak});
            break;
        case CmdType::Cancel: cancel(c.account, c.orderId); break;
        case CmdType::Modify: modify(c.account, c.orderId, c.price, c.qty); break;
        case CmdType::AdvanceTime: advanceTime((uint64_t)c.value); break;
        case CmdType::BeginAuction: beginAuction(c.symbol); break;
        case CmdType::EndAuction: endAuction(c.symbol, c.flag != 0); break;
    }
}

// ---- book callbacks -------------------------------------------------------------------------

void Exchange::release(const OrderMeta& m, uint32_t qty) {
    Account& a = accounts_[m.account];
    if (m.side == Side::Buy) a.reservedCash -= (int64_t)qty * m.resPrice;
    else a.reservedShares[m.symbol] -= qty;
}

void Exchange::afterBookCall(uint32_t sym) {
    SymbolState& st = syms_[sym];
    if (!st.tripped) return;
    st.tripped = false;
    if (st.status != SymbolStatus::Open) return;
    // Halt: no matching for haltNs; orders collect and the halt ends with a reopening auction.
    st.book->beginAuction();
    st.haltEnd = clock_.nowNs + cfg_.haltNs;
    setStatus(sym, SymbolStatus::Halted);
}

Reason Exchange::onTrigger(uint64_t id, Side side, OrderType type, uint32_t qty) {
    if (side != Side::Buy || type != OrderType::Market) return Reason::None;  // reserved at submit
    // Stop-market buy: reserve the worst sweep price now, or reject the triggered order.
    OrderMeta* m = metas_.find(id);
    int32_t px = syms_[cur_].book->buySweepPrice(qty);
    Account& a = accounts_[m->account];
    if (a.availableCash() < (int64_t)qty * px) return Reason::InsufficientCash;
    m->resPrice = px;
    a.reservedCash += (int64_t)qty * px;
    return Reason::None;
}

void Exchange::onEvent(const BookEvent& e) {
    OrderMeta* m = e.id ? metas_.find(e.id) : nullptr;
    uint32_t acct = m ? m->account : 0;
    int32_t aux = 0;
    switch (e.kind) {
        case EvKind::Trade: {
            const OrderMeta* sm = metas_.find(e.otherId);
            ES_ASSERT(m && sm && e.price <= m->resPrice);  // a buy never pays more than it reserved
            Account& b = accounts_[m->account];
            Account& s = accounts_[sm->account];
            int64_t notional = (int64_t)e.price * e.qty;
            b.cash -= notional;
            b.reservedCash -= (int64_t)e.qty * m->resPrice;
            b.shares[cur_] += e.qty;
            s.cash += notional;
            s.reservedShares[cur_] -= e.qty;
            s.shares[cur_] -= e.qty;
            aux = (int32_t)sm->account;
            SymbolState& st = syms_[cur_];
            if (st.breaker.onTrade(clock_.nowNs, e.price) && st.status == SymbolStatus::Open && !st.tripped) {
                st.tripped = true;
                st.book->requestHalt();
            }
            break;
        }
        case EvKind::Done:
        case EvKind::Rejected:
            if (m) {
                release(*m, e.qty);
                OrderMeta copy = *m;
                metas_.erase(e.id);
                m = nullptr;
                acct = copy.account;
            }
            break;
        default: break;
    }
    logEvent(e.kind, cur_, acct, e.side, e.reason, e.id, e.price, e.qty, aux, 0, e.otherId);
}

// ---- invariants -----------------------------------------------------------------------------

const char* Exchange::checkInvariants() const {
    size_t booked = 0;
    for (uint32_t s = 0; s < cfg_.symbols; ++s) {
        const SymbolState& st = syms_[s];
        if (const char* bad = st.book->checkInvariants()) return bad;
        if (st.book->inAuction() != (st.status != SymbolStatus::Open)) return "book auction mode != symbol status";
        booked += st.book->orderCount();
    }
    if (booked != metas_.size()) return "exchange order metadata != orders in books";
    // Conservation: trading moves cash and shares between accounts, never creates them.
    int64_t cash = 0;
    std::vector<int64_t> shares(cfg_.symbols, 0);
    std::vector<int64_t> resCash(accounts_.size(), 0);
    std::vector<int64_t> resShares(accounts_.size() * cfg_.symbols, 0);
    for (auto& a : accounts_) {
        cash += a.cash;
        for (uint32_t s = 0; s < cfg_.symbols; ++s) shares[s] += a.shares[s];
    }
    if (cash != totalCash_) return "cash not conserved";
    if (shares != totalShares_) return "shares not conserved";
    // Reservations equal what the open orders need.
    const char* bad = nullptr;
    metas_.forEach([&](uint64_t id, const OrderMeta& m) {
        const Order* o = syms_[m.symbol].book->find(id);
        if (!o) { bad = "order metadata without a book order"; return; }
        if (m.side == Side::Buy) {
            if (o->level && m.resPrice != o->priceTicks) bad = "resting buy reserved at wrong price";
            resCash[m.account] += (int64_t)o->qty * m.resPrice;
        } else {
            resShares[m.account * cfg_.symbols + m.symbol] += o->qty;
        }
    });
    if (bad) return bad;
    for (size_t i = 0; i < accounts_.size(); ++i) {
        const Account& a = accounts_[i];
        if (a.reservedCash != resCash[i]) return "reserved cash != open buy orders";
        if (a.reservedCash < 0 || a.cash < a.reservedCash) return "cash below reservations";
        for (uint32_t s = 0; s < cfg_.symbols; ++s) {
            if (a.reservedShares[s] != resShares[i * cfg_.symbols + s]) return "reserved shares != open sell orders";
            if (a.shares[s] < a.reservedShares[s] || a.reservedShares[s] < 0) return "shares below reservations (short)";
        }
    }
    return nullptr;
}

}  // namespace es
