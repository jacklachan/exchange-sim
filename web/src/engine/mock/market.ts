// A small deterministic fake exchange in TypeScript, so the UI can be built and demoed before the
// WASM engine is wired in. Same rules as the C++ engine where it matters to the screen (price-time
// priority, icebergs, stops, FOK via Fenwick, call auctions, 5%/5 min breaker, no-short margin for the
// human), but simplified: bots are not margin-checked and latency numbers are synthetic.
import type {
  AuctionView,
  Book,
  Candle,
  Level,
  MarketStatus,
  OrderType,
  Reject,
  RejectReason,
  ScenarioId,
  Side,
  Snapshot,
  Speed,
  Trade,
  TraceStep,
  TraceStructure,
} from '../protocol';
import { Fenwick, RbTree, Rng, StopHeap, type TraceFn } from './structures';

export const TICK = 0.05;
const P = 4096;
const SEC = 1e9;
const CANDLE_NS = 5 * SEC;
const WINDOW_NS = 300 * SEC;
const HALT_NS = 60 * SEC;
const WARMUP_NS = 300 * SEC;
const HIST_CAP = 40000;
const LADDER = 20;

const SYMBOLS: [string, number][] = [
  ['ARVN', 84.2],
  ['KELP', 42.15],
  ['ORBX', 131.5],
  ['TIDE', 23.85],
  ['VOLT', 67.4],
  ['QUIL', 108.9],
];
const NAMES = ['You', 'MM Alder', 'MM Birch', 'Noise 1', 'Noise 2', 'Noise 3', 'Momentum', 'MeanRev', 'Whale'];
const HUMAN = 0,
  MM1 = 1,
  MM2 = 2,
  MOM = 6,
  MR = 7,
  WHALE = 8;
const NOISE = [3, 4, 5];

export const SCENARIOS: Record<ScenarioId, string> = {
  1: 'Opening bell',
  2: 'Normal day',
  3: 'Flash crash',
  4: 'Fat finger',
  5: 'Cancel storm',
  6: 'Free play',
};

interface Order {
  id: number;
  acct: number;
  sym: number;
  side: Side;
  type: OrderType;
  price: number;
  qty: number; // remaining, including hidden iceberg size
  visible: number;
  peak: number; // 0 = not an iceberg
  stopPrice: number;
  seq: number;
  filled: number;
  resPrice: number; // buy: cash reserved per share
  resShares: boolean;
  pending: boolean; // stop waiting in a heap
}

interface Acct {
  cash: number;
  shares: number[];
  resCash: number;
  resShares: number[];
  startEquity: number;
}

type Sides<T> = Record<Side, T>;

interface Sym {
  i: number;
  name: string;
  base: number; // price of Fenwick index 0
  fair: number;
  fairAnchor: number;
  fairT: number;
  ref: number;
  last: number;
  book: Sides<Map<number, Order[]>>;
  prices: Sides<number[]>; // buy: descending, sell: ascending
  tree: Sides<RbTree>;
  fw: Sides<Fenwick>;
  fwSide: Side;
  buyStops: StopHeap;
  sellStops: StopHeap;
  status: MarketStatus;
  phaseEnd: number;
  maxDq: { t: number; p: number }[];
  minDq: { t: number; p: number }[];
  maxH: number;
  minH: number;
  candles: Candle[];
  trades: Trade[];
  mmIds: number[][];
  noiseIds: number[];
}

type Cmd =
  | { k: 'new'; acct: number; sym: number; side: Side; type: OrderType; price: number; qty: number; peak?: number; stop?: number; noise?: boolean }
  | { k: 'cancel'; acct: number; id: number };

const opp = (s: Side): Side => (s === 'buy' ? 'sell' : 'buy');
const RESTS: OrderType[] = ['limit', 'iceberg'];
const IMMEDIATE: OrderType[] = ['market', 'ioc', 'fok'];
const money = (ticks: number) => '$' + Math.round(ticks * TICK).toLocaleString('en-US');
const px = (ticks: number) => (ticks * TICK).toFixed(2);

export class Market {
  readonly scenario: ScenarioId;
  rng: Rng;
  seq = 0;
  stamp = 0;
  nextId = 1;
  clock = 0;
  syms: Sym[];
  accts: Acct[];
  orders = new Map<number, Order>();
  queue: Cmd[] = [];
  nextBot = 0;
  injections: { t: number; run: () => void }[] = [];
  rejects: Reject[] = [];
  ownFills: { t: number; price: number; side: Side; sym: number }[] = [];
  hist: { seq: number; sym: number; data: Int32Array }[] = [];
  histHead = 0;
  selected = 0;
  tracing = false;
  trace: TraceStep[] = [];
  traceSeq = 0;
  stormRate = 0;
  bucket = -1;
  cancels = 0;
  // UI-driven state
  speed: Speed = 1;
  paused = false;
  inspectorOpen = false;
  inspect: { side: Side; price: number } | null = null;
  range: { fromT: number; toT: number } | null = null;
  travelSeq: number | null = null;

  constructor(scenario: ScenarioId) {
    this.scenario = scenario;
    this.rng = new Rng(0x5eed0000 + scenario);
    this.syms = SYMBOLS.map(([name, price], i) => {
      const a = Math.round(price / TICK);
      return {
        i,
        name,
        base: 0, // Fenwick index = price in ticks (all prices here are below P)
        fair: a,
        fairAnchor: a,
        fairT: 0,
        ref: a,
        last: a,
        book: { buy: new Map(), sell: new Map() },
        prices: { buy: [], sell: [] },
        tree: { buy: Object.assign(new RbTree(), { fmt: px }), sell: Object.assign(new RbTree(), { fmt: px }) },
        fw: { buy: new Fenwick(P), sell: new Fenwick(P) },
        fwSide: 'sell',
        buyStops: new StopHeap('min'),
        sellStops: new StopHeap('max'),
        status: 'OPEN',
        phaseEnd: 0,
        maxDq: [],
        minDq: [],
        maxH: 0,
        minH: 0,
        candles: [],
        trades: [],
        mmIds: [[], [], []],
        noiseIds: [],
      };
    });
    const humanCash = Math.round((scenario === 6 ? 250000 : 100000) / TICK);
    this.accts = NAMES.map((_, i) => {
      const shares = this.syms.map(() => (i === HUMAN ? 300 : 0));
      const cash = i === HUMAN ? humanCash : 0;
      return { cash, shares, resCash: 0, resShares: this.syms.map(() => 0), startEquity: 0 };
    });
    for (const a of this.accts) a.startEquity = this.equity(a);
    this.setupScenario();
  }

  // ---------------- scenarios ----------------

  private setupScenario() {
    const sc = this.scenario;
    const VOLT = 4,
      ORBX = 2,
      KELP = 1;
    if (sc === 1) {
      for (const s of this.syms) {
        s.status = 'PRE-OPEN';
        s.phaseEnd = 30 * SEC;
      }
      return;
    }
    // warm up so the book, chart and leaderboard are populated at t = 0 of the scenario
    this.advanceTo(WARMUP_NS, Infinity);
    const T0 = WARMUP_NS;
    if (sc === 3) {
      this.selected = VOLT;
      const s = this.syms[VOLT];
      this.at(T0 + 1 * SEC, () => {
        const f = Math.round(s.fair);
        for (let k = 3; k <= 90; k += 2)
          this.queue.push({ k: 'new', acct: NOISE[k % 3], sym: VOLT, side: 'buy', type: 'limit', price: f - k, qty: 300 + 50 * (k % 9) });
        for (let k = 0; k < 26; k++) {
          const stop = Math.round(f * (1 - 0.01 - 0.0014 * k));
          this.queue.push({ k: 'new', acct: MOM, sym: VOLT, side: 'sell', type: k % 3 ? 'stop' : 'stopLimit', price: k % 3 ? 0 : stop - 6, stop, qty: 400 + 40 * (k % 7) });
        }
      });
      this.at(T0 + 12 * SEC, () => {
        const f = Math.round(s.fair);
        this.queue.push({ k: 'new', acct: WHALE, sym: VOLT, side: 'sell', type: 'iceberg', price: Math.round(f * 0.975), qty: 30000, peak: 500 });
        s.fair = s.fairAnchor * 0.95;
        s.fairAnchor = s.fairAnchor * 0.975; // partial recovery afterwards
      });
    } else if (sc === 4) {
      this.selected = ORBX;
      const s = this.syms[ORBX];
      this.at(T0 + 6 * SEC, () => this.queue.push({ k: 'new', acct: HUMAN, sym: ORBX, side: 'buy', type: 'fok', price: Math.round(s.fair) + 1, qty: 740 })); // affordable, but far more than the visible depth at that limit
      this.at(T0 + 14 * SEC, () => this.queue.push({ k: 'new', acct: HUMAN, sym: ORBX, side: 'buy', type: 'limit', price: Math.round(s.fair), qty: 5000 }));
    } else if (sc === 5) {
      this.selected = KELP;
      this.at(T0 + 2 * SEC, () => (this.stormRate = 2500));
    }
  }

  private at(t: number, run: () => void) {
    this.injections.push({ t, run });
    this.injections.sort((a, b) => a.t - b.t);
  }

  // ---------------- event loop ----------------

  private totalRate() {
    const pre = this.syms[0].status === 'PRE-OPEN' || this.syms[0].status === 'AUCTION';
    return (pre ? 90 : 60) + 18 + 3 + 3 + 0.05 + this.stormRate;
  }

  nextEventTime() {
    if (this.queue.length) return this.clock;
    const inj = this.injections[0];
    return inj ? Math.min(inj.t, this.nextBot) : this.nextBot;
  }

  // Processes at most one command. Returns false if this call only generated commands.
  processNext(): boolean {
    if (!this.queue.length) {
      const inj = this.injections[0];
      if (inj && inj.t <= this.nextBot) {
        this.setClock(inj.t);
        this.injections.shift();
        inj.run();
      } else {
        this.setClock(this.nextBot);
        this.generate();
        this.nextBot += this.rng.exp(this.totalRate()) * SEC;
      }
      if (!this.queue.length) return false;
    }
    this.exec(this.queue.shift()!);
    return true;
  }

  advanceTo(target: number, maxCmds: number) {
    let n = 0;
    while (n < maxCmds && this.nextEventTime() <= target) if (this.processNext()) n++;
    this.setClock(Math.max(this.clock, Math.min(target, this.nextEventTime())));
    return n;
  }

  step() {
    for (let i = 0; i < 1000; i++) if (this.processNext()) return;
  }

  private setClock(t: number) {
    if (t > this.clock) this.clock = t;
    for (const s of this.syms) {
      if (s.status === 'PRE-OPEN' && this.clock >= s.phaseEnd - 5 * SEC) s.status = 'AUCTION';
      if ((s.status === 'AUCTION' || s.status === 'HALTED') && this.clock >= s.phaseEnd) this.uncross(s);
    }
    const b = Math.floor(this.clock / CANDLE_NS);
    if (b !== this.bucket) {
      this.bucket = b;
      for (const s of this.syms) {
        const c = this.candleAt(s);
        if (s.status === 'HALTED') c.halted = true;
      }
    }
  }

  // ---------------- bots ----------------

  private generate() {
    const r = this.rng.next() * this.totalRate();
    const pre = this.syms[0].status === 'PRE-OPEN' || this.syms[0].status === 'AUCTION';
    let acc = this.stormRate;
    if (r < acc) return this.storm(this.syms[1]);
    const s = this.syms[this.rng.int(0, 5)];
    this.moveFair(s);
    if (r < (acc += pre ? 90 : 60)) return this.noise(s, NOISE[this.rng.int(0, 2)]);
    if (r < (acc += 18)) return this.marketMaker(s, this.rng.next() < 0.5 ? MM1 : MM2);
    if (r < (acc += 3)) return this.momentum(s);
    if (r < (acc += 3)) return this.meanRev(s);
    this.whale(s);
  }

  private moveFair(s: Sym) {
    const dt = Math.max(0, this.clock - s.fairT) / SEC;
    s.fairT = this.clock;
    s.fair += s.fair * 0.0005 * Math.sqrt(dt) * this.rng.normal() + (s.fairAnchor - s.fair) * Math.min(1, 0.004 * dt);
  }

  private push(acct: number, s: Sym, side: Side, type: OrderType, price: number, qty: number, extra: { peak?: number; stop?: number; noise?: boolean } = {}) {
    this.queue.push({ k: 'new', acct, sym: s.i, side, type, price, qty, ...extra });
  }

  private noise(s: Sym, acct: number) {
    const r = this.rng.next();
    const open = s.status === 'OPEN';
    if (s.noiseIds.length > 120) this.queue.push({ k: 'cancel', acct: this.orders.get(s.noiseIds[0])?.acct ?? acct, id: s.noiseIds.shift()! });
    const side: Side = this.rng.next() < 0.5 ? 'buy' : 'sell';
    const qty = this.rng.int(1, 40) * 10;
    if (open && r < 0.12) return this.push(acct, s, side, 'market', 0, qty);
    if (r < 0.3 && s.noiseIds.length) {
      const k = this.rng.int(0, s.noiseIds.length - 1);
      const id = s.noiseIds.splice(k, 1)[0];
      const o = this.orders.get(id);
      if (o) this.queue.push({ k: 'cancel', acct: o.acct, id });
      return;
    }
    const off = open ? this.rng.int(-2, 20) : this.rng.int(-9, 16);
    const f = Math.round(s.fair);
    const price = side === 'buy' ? f - off : f + off;
    this.push(acct, s, side, open && r < 0.36 ? 'ioc' : 'limit', price, qty, { noise: true });
  }

  private marketMaker(s: Sym, acct: number) {
    for (const id of s.mmIds[acct]) if (this.orders.has(id)) this.queue.push({ k: 'cancel', acct, id });
    s.mmIds[acct] = [];
    const inv = this.accts[acct].shares[s.i];
    const skew = Math.max(-3, Math.min(3, Math.round(inv / 400)));
    const half = acct === MM1 ? 2 : 3;
    const f = Math.round(s.fair);
    const size = this.rng.int(20, 60) * 10;
    this.push(acct, s, 'buy', 'limit', f - half - skew, size);
    this.push(acct, s, 'sell', 'limit', f + half - skew, size);
  }

  private storm(s: Sym) {
    const acct = this.rng.next() < 0.5 ? MM1 : MM2;
    const side: Side = this.rng.next() < 0.5 ? 'buy' : 'sell';
    const mine = s.mmIds[acct];
    const keep: number[] = [];
    for (const id of mine) {
      const o = this.orders.get(id);
      if (o && o.side === side) this.queue.push({ k: 'cancel', acct, id });
      else if (o) keep.push(id);
    }
    s.mmIds[acct] = keep;
    const f = Math.round(s.fair);
    const best = s.prices[side][0];
    let price = side === 'buy' ? (best ?? f - 6) + 1 : (best ?? f + 6) - 1;
    if (side === 'buy' ? price >= f : price <= f) price = side === 'buy' ? f - 6 : f + 6; // war reset
    this.push(acct, s, side, 'limit', price, this.rng.int(5, 30) * 10);
  }

  private momentum(s: Sym) {
    if (s.status !== 'OPEN') return;
    const c = s.candles;
    if (c.length > 16) {
      const avg = (n: number) => c.slice(-n).reduce((a, x) => a + x.c, 0) / n;
      const sh = avg(4),
        lg = avg(16);
      if (sh > lg * 1.0008) this.push(MOM, s, 'buy', 'market', 0, this.rng.int(5, 20) * 10);
      else if (sh < lg * 0.9992) this.push(MOM, s, 'sell', 'market', 0, this.rng.int(5, 20) * 10);
    }
    const mine = (h: StopHeap) => h.items.filter((x) => this.orders.get(x.id)?.acct === MOM).length;
    if (mine(s.sellStops) < 3) {
      const stop = Math.round(s.last * (1 - 0.01 - this.rng.next() * 0.02));
      this.push(MOM, s, 'sell', 'stop', 0, this.rng.int(10, 30) * 10, { stop });
    }
    if (mine(s.buyStops) < 3) {
      const stop = Math.round(s.last * (1 + 0.01 + this.rng.next() * 0.02));
      this.push(MOM, s, 'buy', 'stopLimit', stop + 4, this.rng.int(10, 30) * 10, { stop });
    }
  }

  private meanRev(s: Sym) {
    if (s.status !== 'OPEN') return;
    const qty = this.rng.int(10, 30) * 10;
    if (s.last > s.fair * 1.003) this.push(MR, s, 'sell', 'limit', s.last - 1, qty);
    else if (s.last < s.fair * 0.997) this.push(MR, s, 'buy', 'limit', s.last + 1, qty);
  }

  private whale(s: Sym) {
    if (s.status !== 'OPEN') return;
    const side: Side = this.rng.next() < 0.5 ? 'buy' : 'sell';
    const best = s.prices[side][0] ?? Math.round(s.fair);
    this.push(WHALE, s, side, 'iceberg', best, this.rng.int(30, 60) * 100, { peak: 200 });
  }

  // ---------------- matching ----------------

  private tfor(s: Sym, structure: TraceStructure): TraceFn | null {
    if (!this.tracing || s.i !== this.selected) return null;
    return (op, a, b = 0, note = '') => this.trace.push({ op, structure, a, b, note });
  }

  placeHuman(o: { symbol: string; side: Side; type: OrderType; price: number; qty: number; peak?: number; stopPrice?: number }) {
    const sym = this.syms.findIndex((s) => s.name === o.symbol);
    if (sym < 0) return;
    this.exec({ k: 'new', acct: HUMAN, sym, side: o.side, type: o.type, price: o.price, qty: o.qty, peak: o.peak, stop: o.stopPrice });
  }

  cancelHuman(id: number) {
    this.exec({ k: 'cancel', acct: HUMAN, id });
  }

  private exec(c: Cmd) {
    this.seq++;
    if (this.tracing) {
      this.trace = [];
      this.traceSeq = this.seq;
    }
    let sym: number;
    if (c.k === 'new') {
      this.execNew(c);
      sym = c.sym;
    } else {
      const o = this.orders.get(c.id);
      sym = o ? o.sym : this.selected;
      this.execCancel(c);
    }
    this.record(this.syms[sym]);
  }

  private reject(c: Extract<Cmd, { k: 'new' }>, reason: RejectReason, message: string) {
    if (c.acct !== HUMAN) return;
    const s = this.syms[c.sym];
    this.rejects.unshift({ seq: this.seq, time: this.clock, symbol: s.name, side: c.side, type: c.type, qty: c.qty, price: c.price, reason, message });
    if (this.rejects.length > 8) this.rejects.pop();
  }

  private execNew(c: Extract<Cmd, { k: 'new' }>) {
    const s = this.syms[c.sym];
    const a = this.accts[c.acct];
    const t = c.type;
    const isStop = t === 'stop' || t === 'stopLimit';
    if (!Number.isInteger(c.qty) || c.qty <= 0 || c.qty > 1e7) return this.reject(c, 'BadQty', 'Quantity must be a whole number of shares above zero.');
    if (t !== 'market' && t !== 'stop' && !(c.price > 0)) return this.reject(c, 'BadPrice', 'Enter a limit price.');
    if (isStop && !((c.stop ?? 0) > 0)) return this.reject(c, 'BadPrice', 'Enter a stop (trigger) price.');
    if (t === 'iceberg' && !((c.peak ?? 0) > 0 && (c.peak ?? 0) < c.qty)) return this.reject(c, 'BadQty', 'Iceberg peak must be at least 1 and below the total quantity.');
    if (s.status !== 'OPEN' && IMMEDIATE.includes(t)) {
      if (s.status === 'HALTED') return this.reject(c, 'Halted', `${s.name} is halted: market, IOC and FOK orders are rejected until the reopening auction.`);
      return this.reject(c, 'NotImmediateInAuction', `${s.name} is in a call auction: only orders that can rest (limit, iceberg, stops) are accepted.`);
    }
    if (c.acct === HUMAN) {
      if (c.side === 'buy') {
        const per = t === 'market' ? this.sweepPrice(s, c.qty) : t === 'stop' ? c.stop! : c.price;
        const need = per * c.qty;
        const free = a.cash - a.resCash;
        if (need > free) return this.reject(c, 'InsufficientCash', `Margin: needs ${money(need)} buying power, ${money(Math.max(0, free))} available.`);
      } else {
        const free = a.shares[s.i] - a.resShares[s.i];
        if (c.qty > free) return this.reject(c, 'InsufficientShares', `No short selling: ${free} free ${s.name} shares, order needs ${c.qty}.`);
      }
    }
    if (t === 'fok') {
      const avail = this.fokAvailable(s, c.side, c.price);
      if (avail < c.qty)
        return this.reject(c, 'FokUnfillable', `FOK unfillable: ${avail.toLocaleString('en-US')} visible at ${px(c.price)} or better, needs ${c.qty.toLocaleString('en-US')}. Nothing traded.`);
    }
    const o: Order = {
      id: this.nextId++,
      acct: c.acct,
      sym: s.i,
      side: c.side,
      type: t,
      price: t === 'market' || t === 'stop' ? 0 : c.price,
      qty: c.qty,
      visible: 0,
      peak: t === 'iceberg' ? c.peak! : 0,
      stopPrice: isStop ? c.stop! : 0,
      seq: ++this.stamp,
      filled: 0,
      resPrice: 0,
      resShares: false,
      pending: false,
    };
    this.orders.set(o.id, o);
    if (c.acct === MM1 || c.acct === MM2) s.mmIds[c.acct].push(o.id);
    if (c.noise && RESTS.includes(t)) s.noiseIds.push(o.id);
    if (RESTS.includes(t) || isStop) this.reserve(o);
    if (isStop) {
      o.pending = true;
      (o.side === 'buy' ? s.buyStops : s.sellStops).push(
        { id: o.id, stopPrice: o.stopPrice, qty: o.qty, own: o.acct === HUMAN, seq: o.seq },
        this.tfor(s, o.side === 'buy' ? 'buyStops' : 'sellStops'),
      );
    } else {
      if (s.status === 'OPEN') this.match(s, o);
      this.finish(s, o);
    }
    this.runStops(s);
  }

  private finish(s: Sym, o: Order) {
    if (o.qty > 0 && RESTS.includes(o.type)) return this.rest(s, o);
    if (o.qty > 0) this.release(o, o.qty);
    this.orders.delete(o.id);
  }

  private execCancel(c: Extract<Cmd, { k: 'cancel' }>) {
    const o = this.orders.get(c.id);
    const s = o ? this.syms[o.sym] : this.syms[this.selected];
    this.tfor(s, 'hash')?.('hashLookup', c.id, 0, `hash map: id ${c.id} -> ${o ? 'order' : 'not found'} (one probe)`);
    if (!o || o.acct !== c.acct) {
      if (c.acct === HUMAN) {
        this.rejects.unshift({ seq: this.seq, time: this.clock, symbol: s.name, side: 'buy', type: 'limit', qty: 0, price: 0, reason: 'UnknownOrder', message: `Order ${c.id} is no longer open.` });
        if (this.rejects.length > 8) this.rejects.pop();
      }
      return;
    }
    this.cancels++;
    if (o.pending) {
      (o.side === 'buy' ? s.buyStops : s.sellStops).remove(o.id, this.tfor(s, o.side === 'buy' ? 'buyStops' : 'sellStops'));
    } else {
      const q = s.book[o.side].get(o.price)!;
      q.splice(q.indexOf(o), 1);
      this.tfor(s, 'fifo')?.('fifoUnlink', o.id, o.price, `unlink order ${o.id} from level ${px(o.price)}: O(1)`);
      this.fwAdd(s, o.side, o.price, -o.visible);
      if (!q.length) this.removeLevel(s, o.side, o.price);
    }
    this.release(o, o.qty);
    this.orders.delete(o.id);
  }

  private sweepPrice(s: Sym, qty: number) {
    let left = qty;
    let last = Math.round(s.last * 1.2);
    for (const p of s.prices.sell) {
      last = p;
      left -= this.levelQty(s, 'sell', p);
      if (left <= 0) return p;
    }
    return last;
  }

  private fokAvailable(s: Sym, side: Side, price: number) {
    // buy FOK: supply at or below price = prefix sum on the ask tree; sell FOK: demand at or above price = total - prefix(price - 1) on the bid tree
    const fw = s.fw[opp(side)];
    s.fwSide = opp(side);
    const tr = this.tfor(s, side === 'buy' ? 'askFenwick' : 'bidFenwick');
    const i = price - s.base;
    if (side === 'buy') return fw.prefix(i, tr);
    let total = 0;
    for (const p of s.prices.buy) total += this.levelQty(s, 'buy', p);
    return total - fw.prefix(i - 1, tr);
  }

  private reserve(o: Order) {
    const a = this.accts[o.acct];
    if (o.side === 'buy') {
      o.resPrice = o.type === 'stop' ? o.stopPrice : o.price;
      a.resCash += o.resPrice * o.qty;
    } else {
      o.resShares = true;
      a.resShares[o.sym] += o.qty;
    }
  }

  private release(o: Order, q: number) {
    const a = this.accts[o.acct];
    if (o.resPrice) a.resCash -= o.resPrice * q;
    if (o.resShares) a.resShares[o.sym] -= q;
  }

  private fill(o: Order, q: number, price: number) {
    const a = this.accts[o.acct];
    if (o.side === 'buy') {
      a.cash -= q * price;
      a.shares[o.sym] += q;
    } else {
      a.cash += q * price;
      a.shares[o.sym] -= q;
    }
    this.release(o, q);
    o.qty -= q;
    o.filled += q;
    if (o.acct === HUMAN) {
      this.ownFills.push({ t: this.clock, price, side: o.side, sym: o.sym });
      if (this.ownFills.length > 300) this.ownFills.shift();
    }
  }

  private levelQty(s: Sym, side: Side, price: number) {
    let q = 0;
    for (const o of s.book[side].get(price) ?? []) q += o.visible;
    return q;
  }

  private fwAdd(s: Sym, side: Side, price: number, delta: number) {
    s.fwSide = side;
    s.fw[side].add(price - s.base, delta, this.tfor(s, side === 'buy' ? 'bidFenwick' : 'askFenwick'));
  }

  private rest(s: Sym, o: Order) {
    let q = s.book[o.side].get(o.price);
    if (!q) {
      q = [];
      s.book[o.side].set(o.price, q);
      const arr = s.prices[o.side];
      const desc = o.side === 'buy';
      let lo = 0,
        hi = arr.length;
      while (lo < hi) {
        const m = (lo + hi) >> 1;
        if (desc ? arr[m] > o.price : arr[m] < o.price) lo = m + 1;
        else hi = m;
      }
      arr.splice(lo, 0, o.price);
      const tree = s.tree[o.side];
      tree.trace = this.tfor(s, o.side === 'buy' ? 'bidTree' : 'askTree');
      tree.insert(o.price);
    }
    o.visible = o.peak ? Math.min(o.peak, o.qty) : o.qty;
    q.push(o);
    this.tfor(s, 'fifo')?.('fifoAppend', o.id, o.price, `append order ${o.id} at tail of ${px(o.price)}`);
    this.fwAdd(s, o.side, o.price, o.visible);
  }

  private removeLevel(s: Sym, side: Side, price: number) {
    s.book[side].delete(price);
    const arr = s.prices[side];
    arr.splice(arr.indexOf(price), 1);
    const tree = s.tree[side];
    tree.trace = this.tfor(s, side === 'buy' ? 'bidTree' : 'askTree');
    tree.erase(price);
  }

  // Takes tq off the head order of a level: refills icebergs (new seq, back of the queue) and removes empties.
  private consume(s: Sym, side: Side, price: number, r: Order, tq: number) {
    const q = s.book[side].get(price)!;
    r.visible -= tq;
    this.fwAdd(s, side, price, -tq);
    if (r.visible > 0) return;
    q.shift();
    if (r.qty > 0) {
      r.visible = Math.min(r.peak, r.qty);
      r.seq = ++this.stamp;
      q.push(r);
      this.fwAdd(s, side, price, r.visible);
    } else this.orders.delete(r.id);
    if (!q.length) this.removeLevel(s, side, price);
  }

  private match(s: Sym, o: Order) {
    const os = opp(o.side);
    const limit = o.type === 'market' ? null : o.price;
    while (o.qty > 0 && s.status === 'OPEN') {
      const best = s.prices[os][0];
      if (best === undefined) break;
      if (limit !== null && (o.side === 'buy' ? best > limit : best < limit)) break;
      const r = s.book[os].get(best)![0];
      const tq = Math.min(o.qty, r.visible);
      this.trade(s, o.side === 'buy' ? o : r, o.side === 'buy' ? r : o, best, tq, o.side);
      this.consume(s, os, best, r, tq);
    }
  }

  private trade(s: Sym, buy: Order, sell: Order, price: number, qty: number, aggressor: Side | 'none') {
    this.fill(buy, qty, price);
    this.fill(sell, qty, price);
    s.last = price;
    s.trades.unshift({ seq: this.seq, time: this.clock, price, qty, aggressorSide: aggressor, own: buy.acct === HUMAN || sell.acct === HUMAN });
    if (s.trades.length > 80) s.trades.pop();
    const c = this.candleAt(s);
    if (c.v === 0) c.o = c.h = c.l = c.c = price;
    c.h = Math.max(c.h, price);
    c.l = Math.min(c.l, price);
    c.c = price;
    c.v += qty;
    if (s.status === 'OPEN') this.breaker(s, price);
  }

  private breaker(s: Sym, p: number) {
    const t = this.clock;
    while (s.maxDq.length > s.maxH && s.maxDq[s.maxDq.length - 1].p <= p) s.maxDq.pop();
    while (s.minDq.length > s.minH && s.minDq[s.minDq.length - 1].p >= p) s.minDq.pop();
    s.maxDq.push({ t, p });
    s.minDq.push({ t, p });
    while (s.maxDq[s.maxH].t < t - WINDOW_NS) s.maxH++;
    while (s.minDq[s.minH].t < t - WINDOW_NS) s.minH++;
    if (s.maxH > 4096) (s.maxDq = s.maxDq.slice(s.maxH)), (s.maxH = 0);
    if (s.minH > 4096) (s.minDq = s.minDq.slice(s.minH)), (s.minH = 0);
    const hi = s.maxDq[s.maxH].p,
      lo = s.minDq[s.minH].p;
    if ((hi - lo) * 10000 > 500 * lo) {
      s.status = 'HALTED';
      s.phaseEnd = t + HALT_NS;
      this.candleAt(s).halted = true;
    }
  }

  private runStops(s: Sym) {
    for (let guard = 0; guard < 64 && s.status === 'OPEN'; guard++) {
      const fired: Order[] = [];
      const bt = this.tfor(s, 'buyStops'),
        st = this.tfor(s, 'sellStops');
      while (s.buyStops.peek() && s.buyStops.peek()!.stopPrice <= s.last) fired.push(this.orders.get(s.buyStops.pop(bt)!.id)!);
      while (s.sellStops.peek() && s.sellStops.peek()!.stopPrice >= s.last) fired.push(this.orders.get(s.sellStops.pop(st)!.id)!);
      if (!fired.length) return;
      fired.sort((a, b) => a.seq - b.seq);
      for (const o of fired) {
        if (s.status !== 'OPEN') {
          (o.side === 'buy' ? s.buyStops : s.sellStops).push({ id: o.id, stopPrice: o.stopPrice, qty: o.qty, own: o.acct === HUMAN, seq: o.seq }, null);
          continue;
        }
        this.tfor(s, o.side === 'buy' ? 'buyStops' : 'sellStops')?.('trigger', o.id, o.stopPrice, `stop ${px(o.stopPrice)} triggered by last ${px(s.last)} -> ${o.type === 'stop' ? 'market' : 'limit'} order`);
        this.release(o, o.qty);
        o.resPrice = 0;
        o.resShares = false;
        o.pending = false;
        o.type = o.type === 'stop' ? 'market' : 'limit';
        o.seq = ++this.stamp;
        if (o.type === 'limit') this.reserve(o);
        this.match(s, o);
        this.finish(s, o);
      }
    }
  }

  // ---------------- auctions ----------------

  private auctionCalc(s: Sym): Omit<AuctionView, 'symbol'> {
    const tot = (side: Side, p: number) => (s.book[side].get(p) ?? []).reduce((a, o) => a + o.qty, 0);
    const prices = [...new Set([...s.prices.buy, ...s.prices.sell])].sort((a, b) => a - b);
    const curves = prices.map((price) => ({ price, demand: 0, supply: 0 }));
    let acc = 0;
    for (let i = curves.length - 1; i >= 0; i--) curves[i].demand = acc += tot('buy', curves[i].price);
    acc = 0;
    for (const c of curves) c.supply = acc += tot('sell', c.price);
    let best: (typeof curves)[0] | null = null;
    let maxExec = 0;
    for (const c of curves) maxExec = Math.max(maxExec, Math.min(c.demand, c.supply));
    const top = curves.filter((c) => maxExec > 0 && Math.min(c.demand, c.supply) === maxExec);
    const imb = (c: (typeof curves)[0]) => Math.abs(c.demand - c.supply);
    let tieBreak = 'No crossing interest yet: demand never meets supply.';
    if (top.length) {
      const minImb = Math.min(...top.map(imb));
      const byImb = top.filter((c) => imb(c) === minImb);
      best = byImb[0]; // ascending, so the lowest price wins the last tie
      const v = maxExec.toLocaleString('en-US');
      if (top.length === 1) tieBreak = `Maximum volume: ${v} shares trade only at ${px(best.price)}.`;
      else if (byImb.length === 1)
        tieBreak = `${top.length} prices trade ${v} shares; minimum imbalance picks ${px(best.price)} (imbalance ${minImb.toLocaleString('en-US')}).`;
      else tieBreak = `${top.length} prices trade ${v} shares and ${byImb.length} share the minimum imbalance; the lowest price, ${px(best.price)}, wins.`;
    }
    return { curves, clearingPrice: best?.price ?? null, executable: maxExec, imbalance: best ? imb(best) : 0, tieBreak };
  }

  private uncross(s: Sym) {
    const r = this.auctionCalc(s);
    const cp = r.clearingPrice;
    if (cp !== null && r.executable > 0) {
      let left = r.executable;
      while (left > 0) {
        const bb = s.prices.buy[0],
          ba = s.prices.sell[0];
        if (bb === undefined || ba === undefined || bb < cp || ba > cp) break;
        const b = s.book.buy.get(bb)![0],
          a = s.book.sell.get(ba)![0];
        const tq = Math.min(b.visible, a.visible, left);
        this.trade(s, b, a, cp, tq, 'none');
        this.consume(s, 'buy', bb, b, tq);
        this.consume(s, 'sell', ba, a, tq);
        left -= tq;
      }
      this.candleAt(s).auctionPrint = cp;
      if (this.scenario === 1) s.ref = cp;
    }
    s.status = 'OPEN';
    s.maxDq = [];
    s.minDq = [];
    s.maxH = s.minH = 0;
    this.runStops(s);
  }

  // ---------------- history, candles ----------------

  private candleAt(s: Sym): Candle {
    const t = Math.floor(this.clock / CANDLE_NS) * CANDLE_NS;
    const cs = s.candles;
    let c = cs[cs.length - 1];
    if (!c || c.t < t) {
      const close = c ? c.c : s.last;
      let from = c ? Math.max(c.t + CANDLE_NS, t - 400 * CANDLE_NS) : t;
      for (; from <= t; from += CANDLE_NS) cs.push({ t: from, o: close, h: close, l: close, c: close, v: 0, halted: s.status === 'HALTED', auctionPrint: null });
      if (cs.length > 400) cs.splice(0, cs.length - 400);
      c = cs[cs.length - 1];
    }
    return c;
  }

  private ladder(s: Sym, side: Side): Level[] {
    return s.prices[side].slice(0, LADDER).map((price) => {
      let qty = 0,
        own = 0;
      for (const o of s.book[side].get(price)!) {
        qty += o.visible;
        if (o.acct === HUMAN) own += o.visible;
      }
      return { price, qty, own };
    });
  }

  // One compact copy of the top-20 book per command (shortcut: a ring of snapshots, not a persistent segment tree; the WASM engine answers exactly).
  private record(s: Sym) {
    const d = new Int32Array(LADDER * 6);
    const bids = this.ladder(s, 'buy'),
      asks = this.ladder(s, 'sell');
    bids.forEach((l, k) => d.set([l.price, l.qty, l.own], k * 3));
    asks.forEach((l, k) => d.set([l.price, l.qty, l.own], LADDER * 3 + k * 3));
    const e = { seq: this.seq, sym: s.i, data: d };
    if (this.hist.length < HIST_CAP) this.hist.push(e);
    else {
      this.hist[this.histHead] = e;
      this.histHead = (this.histHead + 1) % HIST_CAP;
    }
  }

  private histAt(k: number) {
    return this.hist[(this.histHead + k) % this.hist.length];
  }

  private bookAt(seq: number): Book | null {
    const n = this.hist.length;
    if (!n) return null;
    let lo = 0,
      hi = n - 1,
      at = -1;
    while (lo <= hi) {
      const m = (lo + hi) >> 1;
      if (this.histAt(m).seq <= seq) (at = m), (lo = m + 1);
      else hi = m - 1;
    }
    for (; at >= 0; at--) {
      const e = this.histAt(at);
      if (e.sym !== this.selected) continue;
      const dec = (off: number) => {
        const out: Level[] = [];
        for (let k = 0; k < LADDER; k++) if (e.data[off + k * 3 + 1] > 0) out.push({ price: e.data[off + k * 3], qty: e.data[off + k * 3 + 1], own: e.data[off + k * 3 + 2] });
        return out;
      };
      return { bids: dec(0), asks: dec(LADDER * 3) };
    }
    return { bids: [], asks: [] };
  }

  private equity(a: Acct) {
    return a.cash + a.shares.reduce((sum, q, i) => sum + q * this.syms[i].last, 0);
  }

  // ---------------- snapshot ----------------

  snapshot(stats: { msgsPerSec: number; cancelsPerSec: number }): Snapshot {
    const s = this.syms[this.selected];
    const pct = (x: Sym) => ((x.last - x.ref) / x.ref) * 100;
    const candles = s.candles.slice(-160);
    const pnl = this.accts.map((a, i) => ({ name: NAMES[i], pnl: this.equity(a) - a.startEquity, human: i === HUMAN }));
    pnl.sort((a, b) => b.pnl - a.pnl);
    const rows = pnl.map((r, k) => ({ ...r, rank: k + 1 }));
    const human = this.accts[HUMAN];
    const open = [...this.orders.values()].filter((o) => o.acct === HUMAN);
    let range = null;
    if (this.range) {
      const { fromT, toT } = this.range;
      const inR = s.candles.filter((c) => c.t >= fromT && c.t <= toT && c.v > 0);
      if (inR.length) {
        const n = inR.length;
        range = {
          fromT,
          toT,
          hi: Math.max(...inR.map((c) => c.h)),
          lo: Math.min(...inR.map((c) => c.l)),
          volume: inR.reduce((a, c) => a + c.v, 0),
          queryNs: 60 + 38 * Math.ceil(Math.log2(n + 1)) + ((n * 7) % 11), // synthetic: O(log N) segment tree query
        };
      }
    }
    const taller = s.tree.buy.height() >= s.tree.sell.height() ? s.tree.buy : s.tree.sell;
    const storm = this.stormRate > 0;
    const jitter = Math.sin(this.seq * 0.37) * 0.5 + 0.5;
    let inspector: Snapshot['inspector'] = null;
    if (this.inspectorOpen) {
      const qtyOf = (side: Side) => (p: number) => this.levelQty(s, side, p);
      const lv = this.inspect ?? (s.prices.sell[0] !== undefined ? { side: 'sell' as Side, price: s.prices.sell[0] } : null);
      const q = lv ? s.book[lv.side].get(lv.price) : undefined;
      const fw = s.fw[s.fwSide];
      const focus = fw.touched[0] ?? (s.prices[s.fwSide][0] ?? s.last) - s.base;
      const offset = Math.max(1, Math.min(P - 31, focus - 20));
      const heap = (h: StopHeap) => ({ kind: h.kind, items: h.items.map(({ id, stopPrice, qty, own }) => ({ id, stopPrice, qty, own })) });
      inspector = {
        bidTree: s.tree.buy.view(qtyOf('buy'), s.prices.buy[0] ?? null),
        askTree: s.tree.sell.view(qtyOf('sell'), s.prices.sell[0] ?? null),
        fifo:
          lv && q
            ? { side: lv.side, price: lv.price, orders: q.map((o) => ({ id: o.id, owner: NAMES[o.acct], qty: o.qty, visibleQty: o.visible, seq: o.seq, own: o.acct === HUMAN })) }
            : null,
        fenwick: {
          side: s.fwSide,
          size: P,
          basePrice: s.base + 1, // price of index 1
          offset,
          tree: Array.from(fw.tree.subarray(offset, offset + 32)),
          values: Array.from(fw.raw.subarray(offset, offset + 32)),
          touched: fw.touched.slice(),
          op: fw.op,
        },
        buyStops: heap(s.buyStops),
        sellStops: heap(s.sellStops),
        traceSeq: this.traceSeq,
        trace: this.trace.slice(),
      };
    }
    const minSeq = this.hist.length ? this.histAt(0).seq : 0;
    return {
      seq: this.seq,
      clockNs: this.clock,
      speed: this.speed,
      paused: this.paused,
      scenario: { id: this.scenario, name: SCENARIOS[this.scenario] },
      tickSize: TICK,
      symbols: this.syms.map((x) => ({
        symbol: x.name,
        price: x.last,
        changePct: pct(x),
        sparkline: [...x.candles.slice(-47).map((c) => c.c), x.last],
        status: x.status,
        haltRemainingNs: x.status === 'OPEN' ? 0 : Math.max(0, x.phaseEnd - this.clock),
      })),
      selected: s.name,
      book: { bids: this.ladder(s, 'buy'), asks: this.ladder(s, 'sell') },
      trades: s.trades.slice(0, 60),
      candleNs: CANDLE_NS,
      candles,
      ownFills: this.ownFills.filter((f) => f.sym === s.i && f.t >= (candles[0]?.t ?? 0)).map(({ t, price, side }) => ({ t, price, side })),
      range,
      movers: this.syms.map((x) => ({ symbol: x.name, changePct: pct(x) })).sort((a, b) => Math.abs(b.changePct) - Math.abs(a.changePct)),
      leaderboard: { rows, humanRank: rows.find((r) => r.human)!.rank, traders: rows.length },
      account: {
        cash: human.cash,
        reservedCash: human.resCash,
        holdings: this.syms.map((x) => ({ symbol: x.name, qty: human.shares[x.i], reserved: human.resShares[x.i] })),
        pnl: this.equity(human) - human.startEquity,
        openOrders: open.map((o) => ({
          id: o.id,
          symbol: this.syms[o.sym].name,
          side: o.side,
          type: o.type,
          price: o.price,
          qty: o.qty,
          filled: o.filled,
          stopPrice: o.stopPrice || undefined,
          peak: o.peak || undefined,
        })),
      },
      rejects: this.rejects.slice(),
      stats: {
        msgsPerSec: stats.msgsPerSec,
        cancelsPerSec: stats.cancelsPerSec,
        p50Ns: Math.round(storm ? 190 + 20 * jitter : 210 + 30 * jitter),
        p99Ns: Math.round(storm ? 980 + 90 * jitter : 1150 + 140 * jitter),
        restingOrders: this.orders.size,
        treeHeight: taller.height(),
        levels: taller.size,
      },
      auction: s.status === 'OPEN' ? null : { symbol: s.name, ...this.auctionCalc(s) },
      inspector,
      timeTravel: {
        minSeq,
        maxSeq: this.seq,
        seq: this.travelSeq,
        book: this.travelSeq === null ? null : this.bookAt(this.travelSeq),
      },
    };
  }
}
