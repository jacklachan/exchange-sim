// Display formatting. Engine units: price ticks, cash in tick units, simulated nanoseconds.

export const fmtPx = (ticks: number, tick: number) => (ticks * tick).toFixed(2);
export const fmtQty = (q: number) => Math.round(q).toLocaleString('en-US');
export const fmtPct = (p: number) => (p >= 0 ? '+' : '') + p.toFixed(2) + '%';

export function fmtMoney(ticks: number, tick: number, signed = false) {
  const v = ticks * tick;
  const s = Math.abs(v).toLocaleString('en-US', { minimumFractionDigits: 2, maximumFractionDigits: 2 });
  return (v < 0 ? '-' : signed ? '+' : '') + '$' + s;
}

const OPEN_S = 9.5 * 3600; // simulated session clock starts at 09:30:00
export function fmtClock(ns: number, ms = true) {
  const total = OPEN_S + ns / 1e9;
  const h = Math.floor(total / 3600);
  const m = Math.floor((total % 3600) / 60);
  const s = Math.floor(total % 60);
  const pad = (n: number) => String(n).padStart(2, '0');
  const base = `${pad(h)}:${pad(m)}:${pad(s)}`;
  return ms ? base + '.' + String(Math.floor((total * 1000) % 1000)).padStart(3, '0') : base;
}

export function fmtCountdown(ns: number) {
  const s = Math.ceil(ns / 1e9);
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
}

export const fmtNs = (ns: number) => (ns >= 1000 ? (ns / 1000).toFixed(2) + ' µs' : Math.round(ns) + ' ns');
export const fmtRate = (n: number) => (n >= 10000 ? (n / 1000).toFixed(1) + 'k' : fmtQty(n));
