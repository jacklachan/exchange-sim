import { useEffect, useRef, useState } from 'react';
import type { Command, OrderType, RejectReason, Side, Snapshot } from '../engine/protocol';
import { fmtPx, fmtQty } from '../format';

const TYPES: { t: OrderType; label: string; title: string }[] = [
  { t: 'limit', label: 'Limit', title: 'Rests at your price until filled or cancelled' },
  { t: 'market', label: 'Market', title: 'Fills now at any price; the rest expires' },
  { t: 'ioc', label: 'IOC', title: 'Immediate or cancel: fills what it can at your limit, rest expires' },
  { t: 'fok', label: 'FOK', title: 'Fill or kill: all at your limit or nothing (checked with the Fenwick tree)' },
  { t: 'iceberg', label: 'Iceberg', title: 'Shows only the peak; refills from hidden size' },
  { t: 'stop', label: 'Stop', title: 'Becomes a market order when the last trade crosses the stop' },
  { t: 'stopLimit', label: 'Stop-lim', title: 'Becomes a limit order when the last trade crosses the stop' },
];

export const REASON: Record<RejectReason, string> = {
  InsufficientCash: 'MARGIN',
  InsufficientShares: 'NO SHORT',
  FokUnfillable: 'FOK',
  Halted: 'HALTED',
  NotImmediateInAuction: 'AUCTION',
  MarketClosed: 'CLOSED',
  BadPrice: 'PRICE',
  BadQty: 'QTY',
  UnknownOrder: 'CANCEL',
};

export interface Prefill {
  price: number;
  side: Side;
  n: number; // bump to re-apply the same level
}

export function OrderEntry({ snap, send, prefill }: { snap: Snapshot; send: (c: Command) => void; prefill: Prefill | null }) {
  const tick = snap.tickSize;
  const [side, setSide] = useState<Side>('buy');
  const [type, setType] = useState<OrderType>('limit');
  const [price, setPrice] = useState('');
  const [stop, setStop] = useState('');
  const [qty, setQty] = useState('100');
  const [peak, setPeak] = useState('20');
  const seen = useRef(snap.rejects[0]?.seq ?? 0);

  useEffect(() => {
    if (!prefill) return;
    setPrice(fmtPx(prefill.price, tick));
    setSide(prefill.side);
  }, [prefill, tick]);

  // reset the price box when switching symbol, so a stale price is never sent
  useEffect(() => setPrice(''), [snap.selected]);

  const usesPrice = type !== 'market' && type !== 'stop';
  const usesStop = type === 'stop' || type === 'stopLimit';
  const best = side === 'buy' ? snap.book.asks[0]?.price : snap.book.bids[0]?.price;
  const ticks = (s: string) => Math.round(parseFloat(s) / tick);
  const q = parseInt(qty, 10);

  const submit = (e: React.FormEvent) => {
    e.preventDefault();
    send({
      type: 'placeOrder',
      order: {
        symbol: snap.selected,
        side,
        type,
        price: usesPrice ? ticks(price || (best !== undefined ? fmtPx(best, tick) : '0')) || 0 : 0,
        qty: Number.isFinite(q) ? q : 0,
        peak: type === 'iceberg' ? parseInt(peak, 10) || 0 : undefined,
        stopPrice: usesStop ? ticks(stop) || 0 : undefined,
      },
    });
  };

  const shownPrice = usesPrice ? price || (best !== undefined ? fmtPx(best, tick) : '') : '';
  const label = `${side === 'buy' ? 'Buy' : 'Sell'} ${Number.isFinite(q) ? fmtQty(q) : '–'} ${snap.selected}${usesPrice && shownPrice ? ' @ ' + shownPrice : type === 'market' ? ' at market' : ''}`;
  const fresh = snap.rejects[0] && snap.rejects[0].seq !== seen.current;
  useEffect(() => {
    seen.current = snap.rejects[0]?.seq ?? 0;
  });

  return (
    <section className="panel oe-panel" aria-label="Order entry">
      <div className="panel-head">
        <span className="title">Order entry</span>
        <span>{snap.selected}</span>
      </div>
      <form className="oe" onSubmit={submit}>
        <div className="sides" role="group" aria-label="Side">
          <button type="button" className="side-btn b" aria-pressed={side === 'buy'} onClick={() => setSide('buy')}>
            Buy
          </button>
          <button type="button" className="side-btn s" aria-pressed={side === 'sell'} onClick={() => setSide('sell')}>
            Sell
          </button>
        </div>
        <div className="types" role="group" aria-label="Order type">
          {TYPES.map((x) => (
            <button key={x.t} type="button" className="btn" aria-pressed={type === x.t} title={x.title} onClick={() => setType(x.t)}>
              {x.label}
            </button>
          ))}
        </div>
        <div className="fields">
          <label className="field">
            Limit price
            <input inputMode="decimal" disabled={!usesPrice} value={usesPrice ? price : ''} placeholder={usesPrice && best !== undefined ? fmtPx(best, tick) : '—'} onChange={(e) => setPrice(e.target.value)} />
          </label>
          <label className="field">
            Quantity
            <input inputMode="numeric" value={qty} onChange={(e) => setQty(e.target.value)} />
          </label>
          <label className="field">
            Stop price
            <input inputMode="decimal" disabled={!usesStop} value={usesStop ? stop : ''} placeholder={usesStop ? 'trigger' : '—'} onChange={(e) => setStop(e.target.value)} />
          </label>
          <label className="field">
            Iceberg peak
            <input inputMode="numeric" disabled={type !== 'iceberg'} value={type === 'iceberg' ? peak : ''} placeholder="—" onChange={(e) => setPeak(e.target.value)} />
          </label>
        </div>
        <button type="submit" className={'submit ' + (side === 'buy' ? 'b' : 's')}>
          {label}
        </button>
        <div className="rejects" aria-live="polite">
          {snap.rejects.length === 0 && <span className="hint">Rejected orders show here with the reason.</span>}
          {snap.rejects.slice(0, 2).map((r, i) => (
            <div key={r.seq + ':' + i} className={'reject' + (i === 0 && fresh ? ' fresh' : '')}>
              <span className="badge reject">{REASON[r.reason]}</span>
              {r.message}
            </div>
          ))}
        </div>
      </form>
    </section>
  );
}
