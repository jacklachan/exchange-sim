// Fenwick tree: the depth array along the bottom, the implicit tree above it. Cell i covers
// (i - lowbit(i), i], so it is drawn as a bar of that span on row log2(lowbit(i)).
import type { FenwickView } from '../engine/protocol';
import { fmtQty } from '../format';
import { alpha, mono, theme } from '../theme';
import { rrect, text } from './draw';

const lowbit = (i: number) => i & -i;
const MAX_ROW = 6;

export function drawFenwick(ctx: CanvasRenderingContext2D, w: number, h: number, f: FenwickView, focusIdx: number | null) {
  const c = theme.c;
  const s = theme.scale;
  const n = f.tree.length;
  const padL = 70 * s,
    padR = 12;
  const cw = (w - padL - padR) / n;
  const x = (i: number) => padL + (i - f.offset) * cw;
  const arrH = 54 * s;
  const idxH = 22 * s;
  const arrTop = h - idxH - arrH;
  const rowH = Math.min(40 * s, (arrTop - 10) / (MAX_ROW + 1));
  const visitOrder = new Map(f.touched.map((i, k) => [i, k + 1]));

  text(ctx, 'tree[i]', padL - 10, arrTop - rowH * 1.5, mono(13), c.muted, 'right');
  text(ctx, 'depth', padL - 10, arrTop + arrH / 2, mono(13), c.muted, 'right');
  text(ctx, 'i', padL - 10, arrTop + arrH + idxH / 2, mono(13), c.muted, 'right');

  // implicit tree
  for (let k = 0; k < n; k++) {
    const i = f.offset + k;
    const lb = lowbit(i);
    const row = Math.min(MAX_ROW, Math.log2(lb));
    const y = arrTop - (row + 1) * rowH - 4;
    const from = Math.max(f.offset, i - lb + 1);
    const x0 = x(from) + 1,
      x1 = x(i) + cw - 1;
    const hit = visitOrder.has(i);
    const focus = focusIdx === i;
    ctx.fillStyle = hit ? alpha(c.accent, focus ? 0.55 : 0.3) : c.panel2;
    ctx.strokeStyle = hit ? c.accent : c.line;
    ctx.lineWidth = focus ? 2 : 1;
    rrect(ctx, x0, y + 2, Math.max(2, x1 - x0), rowH - 4, 3);
    ctx.fill();
    ctx.stroke();
    if (i - lb + 1 < f.offset) text(ctx, '◂', x0 + 2, y + rowH / 2, mono(13), c.muted); // span continues off-window
    const label = fmtQty(f.tree[k]);
    ctx.font = mono(13);
    if (ctx.measureText(label).width + 8 < x1 - x0) text(ctx, label, (x0 + x1) / 2, y + rowH / 2, mono(13), hit ? c.text : c.muted, 'center');
    if (hit) {
      const r = 9 * s;
      ctx.fillStyle = c.accent;
      ctx.beginPath();
      ctx.arc(x1 - r - 1, y - 2, r, 0, Math.PI * 2);
      ctx.fill();
      text(ctx, String(visitOrder.get(i)), x1 - r - 1, y - 1.5, mono(13, 700), c.bg, 'center');
    }
  }

  // depth array
  const vmax = Math.max(1, ...f.values);
  let lastRight = -Infinity; // skip index labels that would overlap the previous one
  for (let k = 0; k < n; k++) {
    const i = f.offset + k;
    const x0 = x(i);
    const hit = visitOrder.has(i);
    ctx.strokeStyle = hit ? c.accent : c.line;
    ctx.lineWidth = hit ? 1.5 : 1;
    ctx.strokeRect(x0 + 0.5, arrTop + 0.5, cw - 1, arrH - 1);
    const vh = (f.values[k] / vmax) * (arrH - 6);
    ctx.fillStyle = alpha(f.side === 'buy' ? c.buy : c.sell, 0.45);
    ctx.fillRect(x0 + 3, arrTop + arrH - 3 - vh, cw - 6, vh);
    const every = Math.max(1, Math.ceil((44 * s) / cw));
    const nearHit = f.touched.some((t) => t !== i && Math.abs(t - i) < every);
    const half = (String(i).length * 8.2 * s) / 2;
    if ((hit || (k % every === 0 && !nearHit)) && x0 + cw / 2 - half > lastRight) {
      text(ctx, String(i), x0 + cw / 2, arrTop + arrH + idxH / 2 + 1, mono(13, hit ? 700 : 400), hit ? c.accent : c.muted, 'center');
      lastRight = x0 + cw / 2 + half + 4;
    }
  }
}
