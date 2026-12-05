// Order book ladder: asks above the spread row, bids below, depth bars scaled to the largest level.
import type { Book, Side } from '../engine/protocol';
import { fmtPx, fmtQty } from '../format';
import { alpha, mono, reducedMotion, theme } from '../theme';
import { hline, text } from './draw';

export interface LadderGeom {
  top: number;
  rowH: number;
  n: number;
  rowAt(y: number): { side: Side; price: number } | null;
}

export interface FlashState {
  qty: Map<string, number>;
  at: Map<string, number>;
}

const FLASH_MS = 450;

export function drawLadder(
  ctx: CanvasRenderingContext2D,
  w: number,
  h: number,
  now: number,
  book: Book,
  tick: number,
  flash: FlashState,
  opts: { hoverY: number | null; inspected: { side: Side; price: number } | null; auction: boolean; detectChanges: boolean },
): { geom: LadderGeom; animating: boolean } {
  const c = theme.c;
  let rowH = Math.min(26 * theme.scale, h / 41);
  let n = 20;
  const minRow = 16 * theme.scale;
  if (rowH < minRow) {
    rowH = minRow;
    n = Math.max(1, Math.floor((h / rowH - 1) / 2));
  }
  const top = Math.max(0, (h - rowH * (2 * n + 1)) / 2);
  const asks = book.asks.slice(0, n);
  const bids = book.bids.slice(0, n);
  const maxQty = Math.max(1, ...asks.map((l) => l.qty), ...bids.map((l) => l.qty));
  const fs = Math.min(15, Math.max(13, rowH * 0.6));
  const font = mono(fs);
  const priceX = 14 * theme.scale;
  const sizeX = w * 0.5;
  const barX0 = w * 0.54;
  const barW = w - barX0 - 8;
  let animating = false;
  const reduce = reducedMotion();

  const seen = new Set<string>();
  const row = (r: number, side: Side, lvl: { price: number; qty: number; own: number } | undefined) => {
    const y = top + r * rowH;
    const color = side === 'buy' ? c.buy : c.sell;
    if (opts.hoverY !== null && opts.hoverY >= y && opts.hoverY < y + rowH) {
      ctx.fillStyle = c.panel2;
      ctx.fillRect(0, y, w, rowH);
    }
    if (!lvl) {
      text(ctx, '·', priceX, y + rowH / 2, font, alpha(c.muted, 0.5));
      return;
    }
    const key = side + lvl.price;
    seen.add(key);
    if (opts.detectChanges) {
      const prev = flash.qty.get(key);
      if (prev !== lvl.qty) {
        if (prev !== undefined || flash.qty.size > 0) flash.at.set(key, now);
        flash.qty.set(key, lvl.qty);
      }
    }
    const bw = Math.max(1, (lvl.qty / maxQty) * barW);
    ctx.fillStyle = alpha(color, 0.22);
    ctx.fillRect(barX0, y + 2, bw, rowH - 4);
    const age = now - (flash.at.get(key) ?? -1e9);
    if (age < FLASH_MS) {
      ctx.fillStyle = alpha(color, reduce ? 0.14 : 0.24 * (1 - age / FLASH_MS));
      ctx.fillRect(0, y, w, rowH);
      if (!reduce) animating = true;
    }
    if (opts.inspected && opts.inspected.side === side && opts.inspected.price === lvl.price) {
      ctx.fillStyle = c.accent;
      ctx.fillRect(0, y + 1, 3, rowH - 2);
    }
    text(ctx, fmtPx(lvl.price, tick), priceX, y + rowH / 2 + 0.5, font, color);
    text(ctx, fmtQty(lvl.qty), sizeX, y + rowH / 2 + 0.5, font, c.text, 'right');
    if (lvl.own > 0) {
      ctx.strokeStyle = c.text;
      ctx.lineWidth = 1.25;
      ctx.strokeRect(1.5, y + 1.5, w - 3, rowH - 3);
      text(ctx, 'you ' + fmtQty(lvl.own), w - 10, y + rowH / 2 + 0.5, mono(13), c.text, 'right');
    }
  };

  for (let k = 0; k < n; k++) row(n - 1 - k, 'sell', asks[k]);
  for (let k = 0; k < n; k++) row(n + 1 + k, 'buy', bids[k]);
  if (opts.detectChanges) for (const k of flash.qty.keys()) if (!seen.has(k)) flash.qty.delete(k);

  // spread row
  const sy = top + n * rowH;
  ctx.fillStyle = c.panel2;
  ctx.fillRect(0, sy, w, rowH);
  hline(ctx, 0, w, sy, c.line);
  hline(ctx, 0, w, sy + rowH - 1, c.line);
  const ba = asks[0]?.price,
    bb = bids[0]?.price;
  let label = 'one-sided book';
  let color = c.muted;
  if (ba !== undefined && bb !== undefined) {
    const d = ba - bb;
    if (d <= 0) {
      label = opts.auction ? 'CROSSED · auction call' : 'CROSSED';
      color = c.amber;
    } else {
      label = `spread ${fmtPx(d, tick)} · ${d} tick${d === 1 ? '' : 's'}`;
    }
  }
  text(ctx, label, w / 2, sy + rowH / 2 + 0.5, mono(13), color, 'center');

  return {
    animating,
    geom: {
      top,
      rowH,
      n,
      rowAt(y: number) {
        const r = Math.floor((y - top) / rowH);
        if (r >= 0 && r < n) {
          const l = asks[n - 1 - r];
          return l ? { side: 'sell', price: l.price } : null;
        }
        if (r > n && r <= 2 * n) {
          const l = bids[r - n - 1];
          return l ? { side: 'buy', price: l.price } : null;
        }
        return null;
      },
    },
  };
}
