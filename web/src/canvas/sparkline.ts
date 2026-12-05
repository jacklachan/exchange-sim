import { alpha } from '../theme';

export function drawSparkline(ctx: CanvasRenderingContext2D, w: number, h: number, data: number[], color: string) {
  if (data.length < 2) return;
  let lo = Infinity,
    hi = -Infinity;
  for (const v of data) (lo = Math.min(lo, v)), (hi = Math.max(hi, v));
  const pad = 2;
  const span = hi - lo || 1;
  const x = (i: number) => (i / (data.length - 1)) * (w - 2);
  const y = (v: number) => pad + (1 - (v - lo) / span) * (h - 2 * pad);
  ctx.beginPath();
  data.forEach((v, i) => (i ? ctx.lineTo(x(i), y(v)) : ctx.moveTo(x(i), y(v))));
  ctx.strokeStyle = color;
  ctx.lineWidth = 1.25;
  ctx.lineJoin = 'round';
  ctx.stroke();
  ctx.lineTo(x(data.length - 1), h);
  ctx.lineTo(0, h);
  ctx.closePath();
  ctx.fillStyle = alpha(color, 0.1);
  ctx.fill();
  ctx.fillStyle = color;
  ctx.beginPath();
  ctx.arc(x(data.length - 1), y(data[data.length - 1]), 2, 0, Math.PI * 2);
  ctx.fill();
}
