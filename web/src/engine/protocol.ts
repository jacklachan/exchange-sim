// The whole contract between the UI and an engine (mock, WASM worker or WebSocket fallback).
// Units follow the engine: prices are integer ticks (multiply by Snapshot.tickSize to display),
// cash is tick units (price ticks x shares), times are simulated nanoseconds since session start.

export type Side = 'buy' | 'sell';
export type OrderType = 'limit' | 'market' | 'ioc' | 'fok' | 'iceberg' | 'stop' | 'stopLimit';
export type Speed = 1 | 10 | 100 | 'max';
export type ScenarioId = 1 | 2 | 3 | 4 | 5 | 6;
export type MarketStatus = 'PRE-OPEN' | 'AUCTION' | 'OPEN' | 'HALTED';

export interface OrderRequest {
  symbol: string;
  side: Side;
  type: OrderType;
  price: number; // ticks; 0 for market / stop
  qty: number;
  peak?: number; // iceberg visible slice
  stopPrice?: number; // ticks; stop and stopLimit
}

export type Command =
  | { type: 'loadScenario'; scenario: ScenarioId }
  | { type: 'setSpeed'; speed: Speed }
  | { type: 'pause' }
  | { type: 'resume' }
  | { type: 'step' } // process exactly one event (only while paused)
  | { type: 'restart' }
  | { type: 'placeOrder'; order: OrderRequest }
  | { type: 'cancelOrder'; id: number }
  | { type: 'selectSymbol'; symbol: string }
  | { type: 'setInspector'; open: boolean; stepMode: boolean } // trace is recorded only in step mode
  | { type: 'inspectLevel'; side: Side; price: number } // FIFO queue shown in the inspector
  | { type: 'rangeQuery'; fromT: number; toT: number } // candle bucket start times, inclusive; fromT < 0 clears
  | { type: 'timeTravel'; seq: number | null } // null = back to live
  | { type: 'requestBenchmarks' }; // reserved for a live in-browser bench; the view reads bench/results.json

export interface SymbolSummary {
  symbol: string;
  price: number;
  changePct: number;
  sparkline: number[]; // recent prices, oldest first
  status: MarketStatus;
  haltRemainingNs: number; // > 0 while HALTED / PRE-OPEN collection
}

export interface Level {
  price: number;
  qty: number; // visible quantity
  own: number; // the human's visible quantity at this level (outlined when > 0)
}

export interface Book {
  bids: Level[]; // best first, up to 20
  asks: Level[]; // best first, up to 20
}

export interface Trade {
  seq: number;
  time: number;
  price: number;
  qty: number;
  aggressorSide: Side | 'none'; // 'none' = auction print
  own: boolean;
}

export interface Candle {
  t: number; // bucket start
  o: number;
  h: number;
  l: number;
  c: number;
  v: number;
  halted: boolean;
  auctionPrint: number | null; // clearing price if an auction uncrossed in this bucket
}

export interface RangeResult {
  fromT: number;
  toT: number;
  hi: number;
  lo: number;
  volume: number;
  queryNs: number;
}

export interface Mover {
  symbol: string;
  changePct: number;
}

export interface LeaderRow {
  rank: number;
  name: string;
  pnl: number; // tick units
  human: boolean;
}

export interface Holding {
  symbol: string;
  qty: number;
  reserved: number; // shares locked by open sells
}

export interface OpenOrder {
  id: number;
  symbol: string;
  side: Side;
  type: OrderType;
  price: number;
  qty: number; // remaining
  filled: number;
  stopPrice?: number;
  peak?: number;
}

export interface Account {
  cash: number;
  reservedCash: number;
  holdings: Holding[];
  pnl: number;
  openOrders: OpenOrder[];
}

export type RejectReason =
  | 'InsufficientCash'
  | 'InsufficientShares'
  | 'FokUnfillable'
  | 'Halted'
  | 'NotImmediateInAuction'
  | 'MarketClosed'
  | 'BadPrice'
  | 'BadQty'
  | 'UnknownOrder';

export interface Reject {
  seq: number;
  time: number;
  symbol: string;
  side: Side;
  type: OrderType;
  qty: number;
  price: number;
  reason: RejectReason;
  message: string; // human-readable, shown under the order entry
}

export interface EngineStats {
  msgsPerSec: number;
  cancelsPerSec: number;
  p50Ns: number;
  p99Ns: number;
  restingOrders: number;
  treeHeight: number; // selected symbol, taller side
  levels: number; // selected symbol, that side's level count (for log2 comparison)
}

export interface AuctionPoint {
  price: number;
  demand: number; // buy qty with limit >= price
  supply: number; // sell qty with limit <= price
}

export interface AuctionView {
  symbol: string;
  curves: AuctionPoint[]; // ascending price
  clearingPrice: number | null;
  executable: number;
  imbalance: number;
  tieBreak: string; // explanation shown on screen
}

// ---- inspector ----

export interface RbNodeView {
  price: number;
  qty: number;
  red: boolean;
  left: number; // index into nodes, -1 = nil
  right: number;
  isBest: boolean;
}

export interface RbTreeView {
  nodes: RbNodeView[];
  root: number; // -1 = empty
  height: number;
  levels: number;
}

export interface FifoOrderView {
  id: number;
  owner: string;
  qty: number;
  visibleQty: number;
  seq: number;
  own: boolean;
}

export interface FifoView {
  side: Side;
  price: number;
  orders: FifoOrderView[]; // time order, head first
}

export interface FenwickView {
  side: Side;
  size: number; // P, number of price ticks indexed
  basePrice: number; // price of index 1
  offset: number; // first 1-based index in the window below
  tree: number[]; // tree[i] for i = offset .. offset + tree.length - 1
  values: number[]; // raw visible depth at the same indices
  touched: number[]; // 1-based indices visited by the last op, in visit order
  op: string; // e.g. "prefix(13)" or "add(2061, -300)"
}

export interface StopView {
  id: number;
  stopPrice: number;
  qty: number;
  own: boolean;
}

export interface HeapView {
  kind: 'min' | 'max'; // buy stops: min-heap, sell stops: max-heap
  items: StopView[]; // array layout, children of i at 2i+1, 2i+2
}

export type TraceOp =
  | 'insertNode'
  | 'eraseNode'
  | 'rotateLeft'
  | 'rotateRight'
  | 'recolor'
  | 'fenwickVisit'
  | 'heapPush'
  | 'heapPop'
  | 'heapSwap'
  | 'hashLookup'
  | 'fifoAppend'
  | 'fifoUnlink'
  | 'trigger';

export type TraceStructure = 'bidTree' | 'askTree' | 'bidFenwick' | 'askFenwick' | 'buyStops' | 'sellStops' | 'fifo' | 'hash';

export interface TraceStep {
  op: TraceOp;
  structure: TraceStructure;
  a: number; // price, index or order id depending on op
  b: number; // second operand (swap partner, delta, ...), 0 if unused
  note: string;
}

export interface InspectorPayload {
  bidTree: RbTreeView;
  askTree: RbTreeView;
  fifo: FifoView | null;
  fenwick: FenwickView;
  buyStops: HeapView;
  sellStops: HeapView;
  traceSeq: number; // seq of the command the trace belongs to
  trace: TraceStep[];
}

export interface TimeTravelView {
  minSeq: number;
  maxSeq: number;
  seq: number | null; // null = live
  book: Book | null; // selected symbol's book at seq
}

export interface Snapshot {
  seq: number; // last processed event
  clockNs: number;
  speed: Speed;
  paused: boolean;
  scenario: { id: ScenarioId; name: string };
  tickSize: number; // currency per tick
  symbols: SymbolSummary[];
  selected: string;
  book: Book;
  trades: Trade[]; // newest first
  candleNs: number;
  candles: Candle[]; // oldest first
  ownFills: { t: number; price: number; side: Side }[]; // chart trade markers
  range: RangeResult | null;
  movers: Mover[];
  leaderboard: { rows: LeaderRow[]; humanRank: number; traders: number };
  account: Account;
  rejects: Reject[]; // newest first
  stats: EngineStats;
  auction: AuctionView | null; // selected symbol, while PRE-OPEN / AUCTION / HALTED
  inspector: InspectorPayload | null; // only while the inspector is open
  timeTravel: TimeTravelView;
}

// public/bench/results.json (written by bench/make_results.py). Latencies in ns, throughput in ops/s.
export interface BenchResults {
  generated?: string;
  machine?: string;
  workloads: {
    name: string;
    description?: string;
    structures: { name: string; p50: number; p99: number; p999: number; throughput: number }[];
  }[];
  notes: Record<string, string>; // per workload name, plus e.g. methodology, cache_effects
}
