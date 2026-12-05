// Position tween keyed by identity (price level, stop id, order id). When a structure changes shape
// (rotation, heap swap, FIFO unlink) every node slides from where it was to where it is now, and
// removed nodes fade out where they were. Positions are normalised (0..1) so resizes do not animate.
import { easeInOut } from './draw';
import { reducedMotion } from '../theme';

export interface P {
  x: number;
  y: number;
}

export class Tween {
  private from = new Map<string, P>();
  private to = new Map<string, P>();
  private gone = new Map<string, P>();
  private start = -1e9;
  private dur = 450;
  private sig = '';

  update(next: Map<string, P>, now: number, dur = 450) {
    let sig = '';
    for (const [k, p] of next) sig += k + ':' + p.x.toFixed(4) + ',' + p.y.toFixed(4) + ';';
    if (sig === this.sig) return;
    const first = this.sig === '';
    this.sig = sig;
    const cur = new Map<string, P>();
    for (const k of this.to.keys()) cur.set(k, this.pos(k, now)!);
    this.gone = new Map();
    for (const [k, p] of cur) if (!next.has(k)) this.gone.set(k, p);
    this.from = cur;
    this.to = next;
    this.start = first || reducedMotion() ? -1e9 : now;
    this.dur = dur;
  }

  progress(now: number) {
    return Math.min(1, Math.max(0, (now - this.start) / this.dur));
  }

  active(now: number) {
    return this.progress(now) < 1;
  }

  pos(k: string, now: number): P | undefined {
    const b = this.to.get(k);
    if (!b) return undefined;
    const a = this.from.get(k);
    if (!a) return b;
    const t = easeInOut(this.progress(now));
    return { x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t };
  }

  // nodes that disappeared in the last change, with their fade-out opacity
  ghosts(now: number): { key: string; p: P; alpha: number }[] {
    const t = this.progress(now);
    if (t >= 1) return [];
    return [...this.gone].map(([key, p]) => ({ key, p, alpha: 1 - t }));
  }

  // nodes that appeared in the last change fade in
  fresh(k: string, now: number) {
    return !this.from.has(k) && this.active(now) ? this.progress(now) : 1;
  }
}
