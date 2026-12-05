// Small TS copies of the engine's structures so the mock inspector shows real shapes and real traces.
// They mirror the C++ (CLRS red-black tree, 1-based Fenwick, binary stop heaps); the WASM build replaces them.
import type { RbTreeView, StopView, TraceOp } from '../protocol';

export type TraceFn = (op: TraceOp, a: number, b?: number, note?: string) => void;

export class Rng {
  private s: number;
  constructor(seed: number) {
    this.s = seed >>> 0 || 1;
  }
  next(): number {
    // mulberry32
    let t = (this.s = (this.s + 0x6d2b79f5) >>> 0);
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  }
  int(lo: number, hi: number): number {
    return lo + Math.floor(this.next() * (hi - lo + 1));
  }
  exp(rate: number): number {
    return -Math.log(1 - this.next()) / rate;
  }
  normal(): number {
    return Math.sqrt(-2 * Math.log(1 - this.next())) * Math.cos(2 * Math.PI * this.next());
  }
}

// ---------------- red-black tree of price levels ----------------

interface RbNode {
  key: number;
  red: boolean;
  left: RbNode;
  right: RbNode;
  parent: RbNode;
}

export class RbTree {
  readonly nil: RbNode;
  root: RbNode;
  size = 0;
  trace: TraceFn | null = null;
  fmt: (key: number) => string = String; // label keys in trace notes (prices)

  constructor() {
    const nil = { key: 0, red: false } as RbNode;
    nil.left = nil.right = nil.parent = nil;
    this.nil = nil;
    this.root = nil;
  }

  private t(op: TraceOp, a: number, b = 0, note = '') {
    this.trace?.(op, a, b, note);
  }

  private recolor(n: RbNode, red: boolean) {
    if (n === this.nil || n.red === red) return;
    n.red = red;
    this.t('recolor', n.key, red ? 1 : 0, `${this.fmt(n.key)} -> ${red ? 'red' : 'black'}`);
  }

  private rotateLeft(x: RbNode) {
    const y = x.right;
    this.t('rotateLeft', x.key, y.key, `rotate left at ${this.fmt(x.key)}`);
    x.right = y.left;
    if (y.left !== this.nil) y.left.parent = x;
    y.parent = x.parent;
    if (x.parent === this.nil) this.root = y;
    else if (x === x.parent.left) x.parent.left = y;
    else x.parent.right = y;
    y.left = x;
    x.parent = y;
  }

  private rotateRight(x: RbNode) {
    const y = x.left;
    this.t('rotateRight', x.key, y.key, `rotate right at ${this.fmt(x.key)}`);
    x.left = y.right;
    if (y.right !== this.nil) y.right.parent = x;
    y.parent = x.parent;
    if (x.parent === this.nil) this.root = y;
    else if (x === x.parent.right) x.parent.right = y;
    else x.parent.left = y;
    y.right = x;
    x.parent = y;
  }

  private find(key: number): RbNode {
    let n = this.root;
    while (n !== this.nil && n.key !== key) n = key < n.key ? n.left : n.right;
    return n;
  }

  insert(key: number) {
    let y = this.nil;
    let x = this.root;
    while (x !== this.nil) {
      y = x;
      if (key === x.key) return;
      x = key < x.key ? x.left : x.right;
    }
    const z: RbNode = { key, red: true, left: this.nil, right: this.nil, parent: y };
    if (y === this.nil) this.root = z;
    else if (key < y.key) y.left = z;
    else y.right = z;
    this.size++;
    this.t('insertNode', key, 0, `insert level ${this.fmt(key)} (red)`);
    let n = z;
    while (n.parent.red) {
      const p = n.parent;
      const g = p.parent;
      if (p === g.left) {
        const u = g.right;
        if (u.red) {
          this.recolor(p, false);
          this.recolor(u, false);
          this.recolor(g, true);
          n = g;
        } else {
          if (n === p.right) {
            n = p;
            this.rotateLeft(n);
          }
          this.recolor(n.parent, false);
          this.recolor(n.parent.parent, true);
          this.rotateRight(n.parent.parent);
        }
      } else {
        const u = g.left;
        if (u.red) {
          this.recolor(p, false);
          this.recolor(u, false);
          this.recolor(g, true);
          n = g;
        } else {
          if (n === p.left) {
            n = p;
            this.rotateRight(n);
          }
          this.recolor(n.parent, false);
          this.recolor(n.parent.parent, true);
          this.rotateLeft(n.parent.parent);
        }
      }
    }
    this.recolor(this.root, false);
  }

  private transplant(u: RbNode, v: RbNode) {
    if (u.parent === this.nil) this.root = v;
    else if (u === u.parent.left) u.parent.left = v;
    else u.parent.right = v;
    v.parent = u.parent;
  }

  erase(key: number) {
    const z = this.find(key);
    if (z === this.nil) return;
    this.size--;
    this.t('eraseNode', key, 0, `erase level ${this.fmt(key)}`);
    let y = z;
    let yRed = y.red;
    let x: RbNode;
    if (z.left === this.nil) {
      x = z.right;
      this.transplant(z, z.right);
    } else if (z.right === this.nil) {
      x = z.left;
      this.transplant(z, z.left);
    } else {
      y = z.right;
      while (y.left !== this.nil) y = y.left;
      yRed = y.red;
      x = y.right;
      if (y.parent === z) x.parent = y;
      else {
        this.transplant(y, y.right);
        y.right = z.right;
        y.right.parent = y;
      }
      this.transplant(z, y);
      y.left = z.left;
      y.left.parent = y;
      this.recolor(y, z.red);
    }
    if (yRed) return;
    while (x !== this.root && !x.red) {
      if (x === x.parent.left) {
        let w = x.parent.right;
        if (w.red) {
          this.recolor(w, false);
          this.recolor(x.parent, true);
          this.rotateLeft(x.parent);
          w = x.parent.right;
        }
        if (!w.left.red && !w.right.red) {
          this.recolor(w, true);
          x = x.parent;
        } else {
          if (!w.right.red) {
            this.recolor(w.left, false);
            this.recolor(w, true);
            this.rotateRight(w);
            w = x.parent.right;
          }
          this.recolor(w, x.parent.red);
          this.recolor(x.parent, false);
          this.recolor(w.right, false);
          this.rotateLeft(x.parent);
          x = this.root;
        }
      } else {
        let w = x.parent.left;
        if (w.red) {
          this.recolor(w, false);
          this.recolor(x.parent, true);
          this.rotateRight(x.parent);
          w = x.parent.left;
        }
        if (!w.right.red && !w.left.red) {
          this.recolor(w, true);
          x = x.parent;
        } else {
          if (!w.left.red) {
            this.recolor(w.right, false);
            this.recolor(w, true);
            this.rotateLeft(w);
            w = x.parent.left;
          }
          this.recolor(w, x.parent.red);
          this.recolor(x.parent, false);
          this.recolor(w.left, false);
          this.rotateRight(x.parent);
          x = this.root;
        }
      }
    }
    this.recolor(x, false);
  }

  height(n: RbNode = this.root): number {
    return n === this.nil ? 0 : 1 + Math.max(this.height(n.left), this.height(n.right));
  }

  view(qtyOf: (price: number) => number, best: number | null): RbTreeView {
    const nodes: RbTreeView['nodes'] = [];
    const walk = (n: RbNode): number => {
      if (n === this.nil) return -1;
      const i = nodes.length;
      nodes.push({ price: n.key, qty: qtyOf(n.key), red: n.red, left: -1, right: -1, isBest: n.key === best });
      nodes[i].left = walk(n.left);
      nodes[i].right = walk(n.right);
      return i;
    };
    const root = walk(this.root);
    return { nodes, root, height: this.height(), levels: this.size };
  }
}

// ---------------- Fenwick tree over price ticks ----------------

export class Fenwick {
  readonly tree: Float64Array;
  readonly raw: Float64Array;
  touched: number[] = [];
  op = '';
  constructor(readonly size: number) {
    this.tree = new Float64Array(size + 1);
    this.raw = new Float64Array(size + 1);
  }
  add(i: number, delta: number, trace: TraceFn | null) {
    if (i < 1 || i > this.size || delta === 0) return;
    this.raw[i] += delta;
    this.touched = [];
    this.op = `add(${i}, ${delta > 0 ? '+' : ''}${delta})`;
    for (; i <= this.size; i += i & -i) {
      this.tree[i] += delta;
      this.touched.push(i);
      trace?.('fenwickVisit', i, delta, `add ${delta > 0 ? '+' : ''}${delta}: climb to ${i} (${i.toString(2)})`);
    }
  }
  prefix(i: number, trace: TraceFn | null): number {
    i = Math.max(0, Math.min(i, this.size));
    this.touched = [];
    this.op = `prefix(${i})`;
    let s = 0;
    for (; i > 0; i -= i & -i) {
      s += this.tree[i];
      this.touched.push(i);
      trace?.('fenwickVisit', i, 0, `prefix visits ${i} (${i.toString(2)})`);
    }
    return s;
  }
}

// ---------------- stop heaps ----------------

export interface Stop extends StopView {
  seq: number;
}

// kind 'min': smallest stop first (buy stops); 'max': largest first (sell stops). Ties: lower seq.
export class StopHeap {
  items: Stop[] = [];
  constructor(readonly kind: 'min' | 'max') {}
  private before(a: Stop, b: Stop) {
    if (a.stopPrice !== b.stopPrice) return this.kind === 'min' ? a.stopPrice < b.stopPrice : a.stopPrice > b.stopPrice;
    return a.seq < b.seq;
  }
  private swap(i: number, j: number, trace: TraceFn | null) {
    const h = this.items;
    [h[i], h[j]] = [h[j], h[i]];
    trace?.('heapSwap', i, j, `swap [${i}] <-> [${j}]`);
  }
  push(s: Stop, trace: TraceFn | null) {
    const h = this.items;
    h.push(s);
    trace?.('heapPush', h.length - 1, s.stopPrice, `push stop ${s.stopPrice}`);
    let i = h.length - 1;
    while (i > 0) {
      const p = (i - 1) >> 1;
      if (!this.before(h[i], h[p])) break;
      this.swap(i, p, trace);
      i = p;
    }
  }
  peek(): Stop | undefined {
    return this.items[0];
  }
  pop(trace: TraceFn | null): Stop | undefined {
    const h = this.items;
    if (!h.length) return undefined;
    const top = h[0];
    trace?.('heapPop', 0, top.stopPrice, `pop stop ${top.stopPrice}`);
    const last = h.pop()!;
    if (h.length) {
      h[0] = last;
      this.siftDown(0, trace);
    }
    return top;
  }
  remove(id: number, trace: TraceFn | null): boolean {
    const h = this.items;
    const i = h.findIndex((s) => s.id === id);
    if (i < 0) return false;
    const last = h.pop()!;
    if (i < h.length) {
      h[i] = last;
      this.siftDown(i, trace);
      let j = i;
      while (j > 0 && this.before(h[j], h[(j - 1) >> 1])) {
        this.swap(j, (j - 1) >> 1, trace);
        j = (j - 1) >> 1;
      }
    }
    return true;
  }
  private siftDown(i: number, trace: TraceFn | null) {
    const h = this.items;
    for (;;) {
      const l = 2 * i + 1;
      const r = l + 1;
      let m = i;
      if (l < h.length && this.before(h[l], h[m])) m = l;
      if (r < h.length && this.before(h[r], h[m])) m = r;
      if (m === i) return;
      this.swap(i, m, trace);
      i = m;
    }
  }
}
