// Binary-tree drawings for the inspector: the red-black tree of price levels and both stop heaps.
import type { HeapView, RbTreeView } from '../engine/protocol';
import { fmtPx, fmtQty } from '../format';
import { alpha, mono, theme } from '../theme';
import { rrect, text } from './draw';
import { Tween, type P } from './tween';

export interface TreeNode {
  key: string;
  at: P; // normalised target position
  title: string;
  sub: string;
  fill: string;
  stroke: string;
  ink: string;
  children: string[];
  best?: boolean;
  focus?: boolean;
  selected?: boolean;
  own?: boolean;
}

export interface Area {
  x: number;
  y: number;
  w: number;
  h: number;
}

const WHITE = '#FFFFFF';

export function rbNodes(t: RbTreeView, tick: number, opts: { focus: number | null; selected: number | null }): TreeNode[] {
  const c = theme.c;
  const out: TreeNode[] = [];
  if (t.root < 0) return out;
  const depth = new Map<number, number>();
  let rank = 0;
  const order = new Map<number, number>();
  const walk = (i: number, d: number) => {
    if (i < 0) return;
    walk(t.nodes[i].left, d + 1);
    order.set(i, rank++);
    depth.set(i, d);
    walk(t.nodes[i].right, d + 1);
  };
  walk(t.root, 0);
  const maxD = Math.max(1, ...depth.values());
  t.nodes.forEach((n, i) => {
    out.push({
      key: String(n.price),
      at: { x: (order.get(i)! + 0.5) / t.nodes.length, y: depth.get(i)! / maxD },
      title: fmtPx(n.price, tick),
      sub: fmtQty(n.qty),
      fill: n.red ? c.rbRed : c.rbBlack,
      stroke: n.red ? c.rbRed : c.muted,
      ink: WHITE,
      children: [n.left, n.right].filter((k) => k >= 0).map((k) => String(t.nodes[k].price)),
      best: n.isBest,
      focus: opts.focus === n.price,
      selected: opts.selected === n.price,
    });
  });
  return out;
}

export function heapNodes(hv: HeapView, tick: number, focus: Set<number>): TreeNode[] {
  const c = theme.c;
  const n = hv.items.length;
  const maxL = Math.max(3, Math.floor(Math.log2(Math.max(1, n)))); // small heaps keep compact rows
  const col = hv.kind === 'min' ? c.buy : c.sell;
  return hv.items.map((s, i) => {
    const L = Math.floor(Math.log2(i + 1));
    const pos = i - (2 ** L - 1);
    return {
      key: String(s.id),
      at: { x: (pos + 0.5) / 2 ** L, y: L / maxL },
      title: fmtPx(s.stopPrice, tick),
      sub: fmtQty(s.qty),
      fill: c.panel2,
      stroke: col,
      ink: c.text,
      children: [2 * i + 1, 2 * i + 2].filter((k) => k < n).map((k) => String(hv.items[k].id)),
      best: i === 0,
      focus: focus.has(i),
      own: s.own,
    };
  });
}

// Draws a tree with tweened positions; labels only where neighbours leave room, dots elsewhere.
export function drawTree(ctx: CanvasRenderingContext2D, area: Area, nodes: TreeNode[], tween: Tween, now: number, bestLabel: string) {
  const c = theme.c;
  const s = theme.scale;
  const boxW = 60 * s,
    boxH = 36 * s;
  const padX = Math.min(boxW / 2 + 4, area.w / 2);
  const padTop = 22 * s,
    padBot = boxH / 2 + 4;
  const px = (p: P) => ({ x: area.x + padX + p.x * (area.w - 2 * padX), y: area.y + padTop + p.y * (area.h - padTop - padBot) });
  tween.update(new Map(nodes.map((n) => [n.key, n.at])), now);
  const where = new Map<string, { x: number; y: number }>();
  for (const n of nodes) where.set(n.key, px(tween.pos(n.key, now) ?? n.at));

  // room for a label: distance to the nearest node on the same row (target layout)
  const rows = new Map<number, number[]>();
  for (const n of nodes) {
    const k = Math.round(n.at.y * 1000);
    rows.set(k, [...(rows.get(k) ?? []), px(n.at).x]);
  }
  const room = (n: TreeNode) => {
    const xs = rows.get(Math.round(n.at.y * 1000))!.slice().sort((a, b) => a - b);
    const x = px(n.at).x;
    let gap = Infinity;
    for (const v of xs) if (v !== x) gap = Math.min(gap, Math.abs(v - x));
    return gap;
  };

  ctx.lineWidth = 1;
  for (const n of nodes) {
    const a = where.get(n.key)!;
    for (const ch of n.children) {
      const b = where.get(ch);
      if (!b) continue;
      ctx.strokeStyle = alpha(c.muted, 0.55);
      ctx.beginPath();
      ctx.moveTo(a.x, a.y);
      ctx.lineTo(b.x, b.y);
      ctx.stroke();
    }
  }
  for (const g of tween.ghosts(now)) {
    const p = px(g.p);
    ctx.globalAlpha = g.alpha;
    ctx.strokeStyle = c.muted;
    ctx.setLineDash([3, 3]);
    rrect(ctx, p.x - boxW / 2, p.y - boxH / 2, boxW, boxH, 5);
    ctx.stroke();
    ctx.setLineDash([]);
    ctx.globalAlpha = 1;
  }

  const hits: { key: string; x: number; y: number; r: number }[] = [];
  for (const n of nodes) {
    const p = where.get(n.key)!;
    ctx.globalAlpha = tween.fresh(n.key, now);
    const gap = room(n);
    const big = gap >= boxW + 6;
    const r = big ? boxW / 2 : Math.max(4, Math.min(10 * s, gap / 2 - 2));
    if (n.focus) {
      ctx.strokeStyle = c.accent;
      ctx.lineWidth = 3;
      if (big) rrect(ctx, p.x - boxW / 2 - 5, p.y - boxH / 2 - 5, boxW + 10, boxH + 10, 8);
      else (ctx.beginPath(), ctx.arc(p.x, p.y, r + 5, 0, Math.PI * 2));
      ctx.stroke();
    }
    ctx.fillStyle = n.fill;
    ctx.strokeStyle = n.best || n.selected ? c.accent : n.own ? c.text : n.stroke;
    ctx.lineWidth = n.best || n.own ? 2 : 1;
    ctx.setLineDash(n.selected && !n.best ? [3, 2] : []);
    if (big) rrect(ctx, p.x - boxW / 2, p.y - boxH / 2, boxW, boxH, 5);
    else (ctx.beginPath(), ctx.arc(p.x, p.y, r, 0, Math.PI * 2));
    ctx.fill();
    ctx.stroke();
    ctx.setLineDash([]);
    if (big) {
      text(ctx, n.title, p.x, p.y - boxH * 0.2, mono(13, 600), n.ink, 'center');
      text(ctx, n.sub, p.x, p.y + boxH * 0.24, mono(13), alpha(n.ink === WHITE ? '#FFFFFF' : c.text, 0.75), 'center');
    }
    if (n.best) text(ctx, bestLabel, p.x, p.y - (big ? boxH / 2 : r) - 9 * s, mono(13, 600), c.accent, 'center');
    ctx.globalAlpha = 1;
    hits.push({ key: n.key, x: p.x, y: p.y, r: big ? boxW / 2 : r + 3 });
  }
  return {
    animating: tween.active(now),
    hit(x: number, y: number) {
      for (const h of hits) if (Math.abs(x - h.x) <= h.r && Math.abs(y - h.y) <= Math.max(h.r, boxH / 2)) return h.key;
      return null;
    },
  };
}
