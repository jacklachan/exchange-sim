// Sanity checks for the TS mock market (not the real engine). Run: npm run check:mock
import { Market } from '../src/engine/mock/market';
import type { RbTreeView, ScenarioId } from '../src/engine/protocol';

function assert(cond: unknown, msg: string): asserts cond {
  if (!cond) throw new Error('FAIL: ' + msg);
}

function checkTree(t: RbTreeView, name: string) {
  if (t.root < 0) return;
  assert(!t.nodes[t.root].red, name + ' root black');
  let bh = -1;
  const walk = (i: number, lo: number, hi: number, black: number) => {
    if (i < 0) {
      if (bh < 0) bh = black;
      assert(bh === black, name + ' equal black height');
      return;
    }
    const n = t.nodes[i];
    assert(n.price > lo && n.price < hi, name + ' BST order');
    for (const c of [n.left, n.right]) if (c >= 0) assert(!(n.red && t.nodes[c].red), name + ' no red-red');
    walk(n.left, lo, n.price, black + (n.red ? 0 : 1));
    walk(n.right, n.price, hi, black + (n.red ? 0 : 1));
  };
  walk(t.root, -Infinity, Infinity, 0);
  assert(t.nodes.length === t.levels, name + ' node count');
}

for (const sc of [1, 2, 3, 4, 5, 6] as ScenarioId[]) {
  const m = new Market(sc);
  m.inspectorOpen = true;
  const start = m.clock;
  let halted = false, crossedOpen = 0, auctionPrints = 0;
  for (let k = 0; k < 120; k++) {
    m.advanceTo(m.clock + 1e9, Infinity);
    for (let i = 0; i < 6; i++) {
      m.selected = i;
      const s = m.snapshot({ msgsPerSec: 0, cancelsPerSec: 0 });
      const sym = s.symbols[i];
      if (sym.status === 'HALTED') halted = true;
      if (sym.status === 'OPEN' && s.book.bids[0] && s.book.asks[0] && s.book.bids[0].price >= s.book.asks[0].price) crossedOpen++;
      checkTree(s.inspector!.bidTree, sym.symbol + ' bids');
      checkTree(s.inspector!.askTree, sym.symbol + ' asks');
      auctionPrints = Math.max(auctionPrints, s.candles.filter((c) => c.auctionPrint !== null).length);
    }
  }
  const a = m.accts[0];
  assert(a.cash >= 0 && a.resCash === 0, `sc${sc} human reservations clean (cash ${a.cash}, res ${a.resCash})`);
  assert(crossedOpen === 0, `sc${sc} book crossed while OPEN (${crossedOpen})`);
  const reasons = m.rejects.map((r) => r.reason);
  if (sc === 1) assert(auctionPrints > 0, 'sc1 opening auction printed');
  if (sc === 3) assert(halted, 'sc3 halts');
  if (sc === 3) assert(m.syms[4].trades.length > 0, 'sc3 trades');
  if (sc === 4) assert(reasons.includes('FokUnfillable') && reasons.includes('InsufficientCash'), 'sc4 rejects ' + reasons);
  if (sc !== 3) assert(!halted, `sc${sc} should not halt`);
  console.log(`scenario ${sc}: ok  seq=${m.seq} clock=${((m.clock - start) / 1e9).toFixed(0)}s resting=${m.orders.size} halted=${halted} rejects=${reasons.join(',')}`);
}
