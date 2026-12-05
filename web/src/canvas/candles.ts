// Candlesticks + volume, halt shading, auction prints, own fills and the drag-selected range query.
import type { Snapshot } from '../engine/protocol';
import { fmtClock, fmtNs, fmtPx, fmtQty } from '../format';
import { alpha, mono, sans, theme } from '../theme';
import { hline, niceTicks, rrect, text, vline } from './draw';

export interface ChartGeom {
  plotX: number;
  plotW: number;
  tAt(x: number): number | null; // candle bucket at x
}

export interface ChartUi {
  drag: { a: number; b: number } | null; // candle times while dragging
  hoverX: number | null;
}

export function drawChart(ctx: CanvasRenderingContext2D, w: number, h: number, snap: Snapshot, ui: ChartUi): ChartGeom {
  const c = theme.c;
  const tick = snap.tickSize;
  const axisW = 66 * theme.scale;
  const topPad = 30 * theme.scale;
  const timeH = 24 * theme.scale;
  const plotX = 8;
  const plotW = w - axisW - plotX;
  const plotBottom = h - timeH;
  const volH = Math.round((plotBottom - topPad) * 0.2);
  const priceBottom = plotBottom - volH - 8;
  const spacing = Math.max(6, Math.min(14, plotW / 100));
  const count = Math.max(1, Math.min(snap.candles.length, Math.floor(plotW / spacing)));
  const cs = snap.candles.slice(-count);
  const xOf = (i: number) => plotX + plotW - (cs.length - i - 0.5) * spacing;
  const geom: ChartGeom = {
    plotX,
    plotW,
    tAt(x) {
      if (!cs.length) return null;
      const i = Math.round(cs.length - 0.5 - (plotX + plotW - x) / spacing);
      return cs[Math.max(0, Math.min(cs.length - 1, i))].t;
    },
  };
  if (!cs.length) {
    text(ctx, 'waiting for the first trade', w / 2, h / 2, sans(14), c.muted, 'center');
    return geom;
  }

  let lo = Infinity,
    hi = -Infinity,
    vmax = 1;
  for (const k of cs) {
    lo = Math.min(lo, k.l);
    hi = Math.max(hi, k.h);
    vmax = Math.max(vmax, k.v);
  }
  const last = snap.symbols.find((s) => s.symbol === snap.selected)?.price ?? cs[cs.length - 1].c;
  lo = Math.min(lo, last);
  hi = Math.max(hi, last);
  const pad = Math.max(2, (hi - lo) * 0.08);
  lo -= pad;
  hi += pad;
  const y = (p: number) => topPad + (1 - (p - lo) / (hi - lo)) * (priceBottom - topPad);

  // grid + price axis
  for (const p of niceTicks(lo * tick, hi * tick, 6)) {
    const yy = y(p / tick);
    hline(ctx, plotX, plotX + plotW, yy, alpha(c.line, 0.9));
    text(ctx, p.toFixed(2), w - 8, yy, mono(13), c.muted, 'right');
  }
  hline(ctx, plotX, plotX + plotW, priceBottom + 4, c.line);

  // halt shading, one band per contiguous run
  for (let i = 0; i < cs.length; i++) {
    if (!cs[i].halted) continue;
    let j = i;
    while (j + 1 < cs.length && cs[j + 1].halted) j++;
    const x0 = xOf(i) - spacing / 2,
      x1 = xOf(j) + spacing / 2;
    ctx.fillStyle = alpha(c.sell, 0.13);
    ctx.fillRect(x0, topPad - 6, x1 - x0, plotBottom - topPad + 6);
    text(ctx, 'HALT', x0 + 4, topPad + 2, mono(13, 600), c.sell, 'left', 'top');
    i = j;
  }

  // selected range (drag in progress or the engine's answer)
  const sel = ui.drag ? { fromT: Math.min(ui.drag.a, ui.drag.b), toT: Math.max(ui.drag.a, ui.drag.b) } : snap.range;
  if (sel) {
    const i0 = cs.findIndex((k) => k.t >= sel.fromT);
    let i1 = -1;
    for (let k = cs.length - 1; k >= 0; k--) if (cs[k].t <= sel.toT) ((i1 = k), (k = -1));
    if (i0 >= 0 && i1 >= i0) {
      const x0 = xOf(i0) - spacing / 2,
        x1 = xOf(i1) + spacing / 2;
      ctx.fillStyle = alpha(c.accent, 0.08);
      ctx.fillRect(x0, topPad - 6, x1 - x0, plotBottom - topPad + 6);
      vline(ctx, x0, topPad - 6, plotBottom, alpha(c.accent, 0.6));
      vline(ctx, x1, topPad - 6, plotBottom, alpha(c.accent, 0.6));
      const r = snap.range;
      if (r && !ui.drag) {
        hline(ctx, x0, x1, y(r.hi), c.accent, [4, 3]);
        hline(ctx, x0, x1, y(r.lo), c.accent, [4, 3]);
      }
    }
  }

  // candles + volume
  const bodyW = Math.max(3, Math.round(spacing * 0.62));
  cs.forEach((k, i) => {
    const x = Math.round(xOf(i));
    const up = k.c >= k.o;
    const col = k.v === 0 ? c.muted : up ? c.buy : c.sell;
    if (k.v === 0) {
      hline(ctx, x - bodyW / 2, x + bodyW / 2, y(k.c), alpha(c.muted, 0.6));
      return;
    }
    vline(ctx, x, y(k.h), y(k.l), col);
    const top = y(Math.max(k.o, k.c)),
      bot = y(Math.min(k.o, k.c));
    ctx.fillStyle = col;
    ctx.fillRect(x - Math.floor(bodyW / 2), top, bodyW, Math.max(1, bot - top));
    const vh = (k.v / vmax) * volH;
    ctx.fillStyle = alpha(col, 0.45);
    ctx.fillRect(x - Math.floor(bodyW / 2), plotBottom - vh, bodyW, vh);
  });

  // auction prints: amber diamonds at the clearing price
  cs.forEach((k, i) => {
    if (k.auctionPrint === null) return;
    const x = xOf(i),
      yy = y(k.auctionPrint),
      r = 6 * theme.scale;
    vline(ctx, x, topPad - 6, plotBottom, alpha(c.amber, 0.5), [2, 3]);
    ctx.fillStyle = c.amber;
    ctx.beginPath();
    ctx.moveTo(x, yy - r);
    ctx.lineTo(x + r, yy);
    ctx.lineTo(x, yy + r);
    ctx.lineTo(x - r, yy);
    ctx.closePath();
    ctx.fill();
    ctx.strokeStyle = c.panel;
    ctx.lineWidth = 1.5;
    ctx.stroke();
    text(ctx, 'AUCTION ' + fmtPx(k.auctionPrint, tick), x + r + 4, yy, mono(13, 600), c.amber);
  });

  // the human's fills
  const t0 = cs[0].t;
  for (const f of snap.ownFills) {
    const i = Math.floor((f.t - t0) / snap.candleNs);
    if (i < 0 || i >= cs.length) continue;
    const x = xOf(i),
      yy = y(f.price);
    const s = 5 * theme.scale;
    ctx.fillStyle = f.side === 'buy' ? c.buy : c.sell;
    ctx.strokeStyle = c.text;
    ctx.lineWidth = 1;
    ctx.beginPath();
    if (f.side === 'buy') {
      ctx.moveTo(x, yy + 3);
      ctx.lineTo(x - s, yy + 3 + s * 1.6);
      ctx.lineTo(x + s, yy + 3 + s * 1.6);
    } else {
      ctx.moveTo(x, yy - 3);
      ctx.lineTo(x - s, yy - 3 - s * 1.6);
      ctx.lineTo(x + s, yy - 3 - s * 1.6);
    }
    ctx.closePath();
    ctx.fill();
    ctx.stroke();
  }

  // last price line + axis tag
  const ly = y(last);
  const lastUp = last >= cs[cs.length - 1].o;
  hline(ctx, plotX, plotX + plotW, ly, alpha(lastUp ? c.buy : c.sell, 0.7), [3, 3]);
  ctx.fillStyle = lastUp ? c.buy : c.sell;
  const tagH = 20 * theme.scale;
  rrect(ctx, plotX + plotW + 2, ly - tagH / 2, axisW - 4, tagH, 3);
  ctx.fill();
  text(ctx, fmtPx(last, tick), w - 8, ly + 0.5, mono(13, 600), c.bg, 'right');

  // time axis
  const every = Math.max(1, Math.ceil((92 * theme.scale) / spacing));
  cs.forEach((k, i) => {
    if (Math.round(k.t / snap.candleNs) % every) return;
    vline(ctx, xOf(i), plotBottom, plotBottom + 4, c.line);
    text(ctx, fmtClock(k.t, false), xOf(i), plotBottom + 6, mono(13), c.muted, 'center', 'top');
  });

  // hover crosshair + OHLC legend
  let hk = cs[cs.length - 1];
  if (ui.hoverX !== null && ui.hoverX >= plotX && ui.hoverX <= plotX + plotW) {
    const t = geom.tAt(ui.hoverX);
    const i = cs.findIndex((k) => k.t === t);
    if (i >= 0) {
      hk = cs[i];
      vline(ctx, xOf(i), topPad - 6, plotBottom, alpha(c.muted, 0.6), [2, 2]);
    }
  }
  let lx = plotX + 4;
  const ty = 14 * theme.scale;
  const seg = (label: string, val: string, col: string) => {
    text(ctx, label, lx, ty, mono(13), c.muted);
    lx += ctx.measureText(label).width + 4;
    text(ctx, val, lx, ty, mono(13), col);
    lx += ctx.measureText(val).width + 12;
  };
  const hkCol = hk.v === 0 ? c.muted : hk.c >= hk.o ? c.buy : c.sell;
  text(ctx, fmtClock(hk.t, false), lx, ty, mono(13), c.text);
  lx += ctx.measureText(fmtClock(hk.t, false)).width + 14;
  seg('O', fmtPx(hk.o, tick), hkCol);
  seg('H', fmtPx(hk.h, tick), hkCol);
  seg('L', fmtPx(hk.l, tick), hkCol);
  seg('C', fmtPx(hk.c, tick), hkCol);
  seg('V', fmtQty(hk.v), c.text);

  // range answer label
  const r = snap.range;
  if (r && !ui.drag) {
    const label = `HIGH ${fmtPx(r.hi, tick)}   LOW ${fmtPx(r.lo, tick)}   VOL ${fmtQty(r.volume)}`;
    const sub = `segment tree query · ${fmtNs(r.queryNs)}`;
    ctx.font = mono(13, 600);
    const bw = Math.max(ctx.measureText(label).width, ctx.measureText(sub).width) + 20;
    const bx = plotX + plotW - bw - 6,
      by = topPad + 4,
      bh = 44 * theme.scale;
    ctx.fillStyle = alpha(c.panel, 0.94);
    rrect(ctx, bx, by, bw, bh, 4);
    ctx.fill();
    ctx.strokeStyle = c.accent;
    ctx.lineWidth = 1;
    ctx.stroke();
    text(ctx, label, bx + 10, by + bh * 0.32, mono(13, 600), c.text);
    text(ctx, sub, bx + 10, by + bh * 0.72, mono(13), c.accent);
  }
  return geom;
}
