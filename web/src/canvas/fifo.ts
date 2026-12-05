// FIFO queue at one price level: an intrusive doubly linked list, head (oldest) on the left.
// A cancel shows the hash-map jump straight to the node and the node fading out of the chain.
import type { FifoView } from '../engine/protocol';
import { fmtPx, fmtQty } from '../format';
import { alpha, mono, sans, theme } from '../theme';
import { rrect, text } from './draw';
import { Tween } from './tween';

export function drawFifo(ctx: CanvasRenderingContext2D, w: number, h: number, now: number, fifo: FifoView | null, tick: number, tween: Tween, focusId: number | null, lookupId: number | null) {
  const c = theme.c;
  const s = theme.scale;
  if (!fifo) {
    text(ctx, 'Click a tree node or a ladder level to see its FIFO queue.', w / 2, h / 2, sans(14), c.muted, 'center');
    return false;
  }
  const boxW = 128 * s,
    boxH = 46 * s,
    gap = 26 * s;
  const fit = Math.max(1, Math.floor((w - 24 + gap) / (boxW + gap)));
  const shown = fifo.orders.slice(0, fit);
  const y = h / 2 + 8 * s;
  const x0 = 12;
  // normalised positions so resizes do not animate
  tween.update(new Map(shown.map((o, k) => [String(o.id), { x: k / fit, y: 0 }])), now, 500);
  const px = (nx: number) => x0 + nx * fit * (boxW + gap);

  const col = fifo.side === 'buy' ? c.buy : c.sell;
  text(ctx, `${fifo.side === 'buy' ? 'BID' : 'ASK'} ${fmtPx(fifo.price, tick)} · ${fifo.orders.length} order${fifo.orders.length === 1 ? '' : 's'} in time priority`, 12, 16 * s, mono(13, 600), col);
  if (fifo.orders.length > fit) text(ctx, `+${fifo.orders.length - fit} more →`, w - 12, 16 * s, mono(13), c.muted, 'right');

  for (const g of tween.ghosts(now)) {
    const gx = px(g.p.x);
    ctx.globalAlpha = g.alpha;
    ctx.strokeStyle = c.sell;
    ctx.setLineDash([4, 3]);
    rrect(ctx, gx, y - boxH / 2 + (1 - g.alpha) * 30 * s, boxW, boxH, 5);
    ctx.stroke();
    ctx.setLineDash([]);
    text(ctx, `#${g.key} unlinked`, gx + boxW / 2, y + (1 - g.alpha) * 30 * s, mono(13), c.sell, 'center');
    ctx.globalAlpha = 1;
  }

  shown.forEach((o, k) => {
    const p = tween.pos(String(o.id), now)!;
    const bx = px(p.x);
    if (k < shown.length - 1) {
      const nx = px(tween.pos(String(shown[k + 1].id), now)!.x);
      ctx.strokeStyle = c.muted;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(bx + boxW + 3, y - 5);
      ctx.lineTo(nx - 3, y - 5);
      ctx.moveTo(nx - 8, y - 9);
      ctx.lineTo(nx - 3, y - 5);
      ctx.lineTo(nx - 8, y - 1);
      ctx.moveTo(nx - 3, y + 5);
      ctx.lineTo(bx + boxW + 3, y + 5);
      ctx.moveTo(bx + boxW + 8, y + 1);
      ctx.lineTo(bx + boxW + 3, y + 5);
      ctx.lineTo(bx + boxW + 8, y + 9);
      ctx.stroke();
    }
    ctx.globalAlpha = tween.fresh(String(o.id), now);
    ctx.fillStyle = c.panel2;
    ctx.strokeStyle = focusId === o.id ? c.accent : o.own ? c.text : c.line;
    ctx.lineWidth = focusId === o.id ? 2.5 : o.own ? 1.5 : 1;
    rrect(ctx, bx, y - boxH / 2, boxW, boxH, 5);
    ctx.fill();
    ctx.stroke();
    text(ctx, `#${o.id} ${o.owner}`, bx + 8, y - boxH * 0.2, mono(13), c.muted);
    const qty = o.visibleQty < o.qty ? `${fmtQty(o.visibleQty)} / ${fmtQty(o.qty)}` : fmtQty(o.qty);
    text(ctx, qty, bx + 8, y + boxH * 0.22, mono(13, 600), o.visibleQty < o.qty ? c.accent : c.text);
    ctx.globalAlpha = 1;
    if (k === 0) text(ctx, 'head', bx, y + boxH / 2 + 12 * s, mono(13), c.muted);
    if (k === fifo.orders.length - 1) text(ctx, 'tail', bx + boxW, y + boxH / 2 + 12 * s, mono(13), c.muted, 'right');
    if (lookupId === o.id) {
      // hash map lookup: one jump from the id straight to the node
      const hx = w - 12;
      const hy = 36 * s;
      text(ctx, `hash[${o.id}]`, hx, hy, mono(13, 600), c.accent, 'right');
      ctx.strokeStyle = c.accent;
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      ctx.moveTo(hx - 40 * s, hy + 8);
      ctx.quadraticCurveTo(bx + boxW, hy, bx + boxW / 2, y - boxH / 2 - 2);
      ctx.stroke();
    }
  });
  if (shown.length && fifo.orders.some((o) => o.visibleQty < o.qty)) text(ctx, 'iceberg: visible / total', w - 12, h - 10 * s, mono(13), alpha(c.accent, 0.9), 'right');
  return tween.active(now);
}
