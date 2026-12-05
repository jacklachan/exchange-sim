// Benchmark chart: latency percentiles as grouped bars on a log scale, throughput as plain bars.
import type { BenchResults } from '../engine/protocol';
import { fmtNs } from '../format';
import { mono, theme } from '../theme';
import { hline, text } from './draw';

type Workload = BenchResults['workloads'][number];

export const benchColors = () => [theme.c.cat1, theme.c.cat2, theme.c.cat3];

export function drawBench(ctx: CanvasRenderingContext2D, w: number, h: number, wl: Workload) {
  const c = theme.c;
  const s = theme.scale;
  const cols = benchColors();
  const split = Math.round(w * 0.62);
  const top = 26 * s,
    bottom = 28 * s,
    left = 62 * s;
  const ph = h - top - bottom;
  const metrics: { key: 'p50' | 'p99' | 'p999'; label: string }[] = [
    { key: 'p50', label: 'p50' },
    { key: 'p99', label: 'p99' },
    { key: 'p999', label: 'p99.9' },
  ];
  const all = wl.structures.flatMap((st) => [st.p50, st.p99, st.p999]).filter((v) => v > 0);
  const lo = Math.pow(10, Math.floor(Math.log10(Math.min(...all, 10))));
  const hi = Math.pow(10, Math.ceil(Math.log10(Math.max(...all, 100))));
  const y = (v: number) => top + (1 - (Math.log10(Math.max(v, lo)) - Math.log10(lo)) / (Math.log10(hi) - Math.log10(lo))) * ph;
  text(ctx, 'latency per op (log scale)', left, 10 * s, mono(13), c.muted);
  for (let v = lo; v <= hi; v *= 10) {
    hline(ctx, left, split - 16, y(v), c.line);
    text(ctx, fmtNs(v), left - 8, y(v), mono(13), c.muted, 'right');
  }
  const gw = (split - 16 - left) / metrics.length;
  const bw = Math.min(30 * s, (gw * 0.75) / wl.structures.length);
  metrics.forEach((m, g) => {
    const gx = left + g * gw + (gw - bw * wl.structures.length) / 2;
    wl.structures.forEach((st, k) => {
      const v = st[m.key];
      ctx.fillStyle = cols[k % cols.length];
      ctx.fillRect(gx + k * bw + 1, y(v), bw - 2, top + ph - y(v));
    });
    text(ctx, m.label, left + g * gw + gw / 2, top + ph + 8, mono(13), c.text, 'center', 'top');
  });

  // throughput
  const tx = split + 12;
  const tw = w - tx - 8;
  const tmax = Math.max(1, ...wl.structures.map((st) => st.throughput));
  text(ctx, 'throughput (M ops/s)', tx, 10 * s, mono(13), c.muted);
  const mops = (v: number) => v / 1e6;
  const rowH = Math.min(40 * s, ph / wl.structures.length);
  wl.structures.forEach((st, k) => {
    const ry = top + k * rowH;
    text(ctx, st.name.replace(/_/g, ' '), tx, ry + 9 * s, mono(13), c.text);
    const bwid = (st.throughput / tmax) * (tw - 60 * s);
    ctx.fillStyle = cols[k % cols.length];
    ctx.fillRect(tx, ry + 18 * s, bwid, 12 * s);
    text(ctx, mops(st.throughput).toFixed(1), tx + bwid + 6, ry + 24 * s, mono(13), c.text);
  });
}
