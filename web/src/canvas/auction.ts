// Call auction: demand and supply as step curves; the clearing price where executable volume peaks.
import type { AuctionView } from '../engine/protocol';
import { fmtPx, fmtQty } from '../format';
import { alpha, mono, sans, theme } from '../theme';
import { hline, niceTicks, text, vline } from './draw';

export function drawAuction(ctx: CanvasRenderingContext2D, w: number, h: number, a: AuctionView, tick: number) {
  const c = theme.c;
  const pts = a.curves;
  const left = 58 * theme.scale,
    right = 14,
    top = 44 * theme.scale,
    bottom = 26 * theme.scale;
  const pw = w - left - right,
    ph = h - top - bottom;
  if (pts.length < 2 || pw < 40 || ph < 40) {
    text(ctx, 'collecting orders…', w / 2, h / 2, sans(14), c.muted, 'center');
    return;
  }
  const p0 = pts[0].price,
    p1 = pts[pts.length - 1].price;
  const qmax = Math.max(1, ...pts.map((p) => Math.max(p.demand, p.supply)));
  const x = (p: number) => left + ((p - p0) / (p1 - p0 || 1)) * pw;
  const y = (q: number) => top + (1 - q / qmax) * ph;

  for (const q of niceTicks(0, qmax, 4)) {
    hline(ctx, left, left + pw, y(q), c.line);
    text(ctx, q >= 1000 ? q / 1000 + 'k' : String(q), left - 8, y(q), mono(13), c.muted, 'right');
  }
  for (const p of niceTicks(p0 * tick, p1 * tick, Math.max(2, Math.floor(pw / 90)))) {
    text(ctx, p.toFixed(2), x(p / tick), top + ph + 6, mono(13), c.muted, 'center', 'top');
  }

  const step = (key: 'demand' | 'supply', color: string) => {
    ctx.beginPath();
    pts.forEach((pt, i) => {
      const xx = x(pt.price),
        yy = y(pt[key]);
      if (i === 0) ctx.moveTo(xx, yy);
      else ctx.lineTo(xx, y(pts[i - 1][key])), ctx.lineTo(xx, yy);
    });
    ctx.lineTo(left + pw, y(pts[pts.length - 1][key]));
    ctx.strokeStyle = color;
    ctx.lineWidth = 2;
    ctx.stroke();
  };
  // executable volume = min(demand, supply), shaded
  ctx.beginPath();
  ctx.moveTo(x(p0), y(0));
  pts.forEach((pt) => ctx.lineTo(x(pt.price), y(Math.min(pt.demand, pt.supply))));
  ctx.lineTo(x(p1), y(0));
  ctx.closePath();
  ctx.fillStyle = alpha(c.amber, 0.1);
  ctx.fill();
  step('demand', c.buy);
  step('supply', c.sell);
  text(ctx, '— DEMAND  buy qty with limit ≥ p', left, 12 * theme.scale, mono(13, 600), c.buy);
  text(ctx, '— SUPPLY  sell qty with limit ≤ p', left, 29 * theme.scale, mono(13, 600), c.sell);

  if (a.clearingPrice !== null) {
    const cx = x(a.clearingPrice);
    vline(ctx, cx, top, top + ph, c.amber);
    ctx.fillStyle = c.amber;
    ctx.beginPath();
    ctx.arc(cx, y(a.executable), 4.5 * theme.scale, 0, Math.PI * 2);
    ctx.fill();
    const label = `clears ${fmtPx(a.clearingPrice, tick)} · ${fmtQty(a.executable)} sh`;
    ctx.font = mono(13, 600);
    const lw = ctx.measureText(label).width;
    const lx = cx + 8 + lw > left + pw ? cx - 8 - lw : cx + 8;
    text(ctx, label, lx, y(a.executable) - 14 * theme.scale, mono(13, 600), c.amber);
  }
}
