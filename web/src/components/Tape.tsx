import type { Snapshot } from '../engine/protocol';
import { fmtClock, fmtPx, fmtQty } from '../format';

export function Tape({ snap }: { snap: Snapshot }) {
  // stable keys: trades of one command share a seq, so number them oldest-first inside the seq
  const keys: string[] = new Array(snap.trades.length);
  let run = 0;
  for (let i = snap.trades.length - 1; i >= 0; i--) {
    run = i < snap.trades.length - 1 && snap.trades[i + 1].seq === snap.trades[i].seq ? run + 1 : 0;
    keys[i] = snap.trades[i].seq + '.' + run;
  }
  return (
    <section className="panel" aria-label="Trade tape">
      <div className="panel-head">
        <span className="title">Tape</span>
        <span>{snap.selected}</span>
        <span className="spacer" />
        <span className="hint">
          <span className="buy">buy</span> / <span className="sell">sell</span> aggressor · <span className="amber">auction</span>
        </span>
      </div>
      <div className="tape-headrow">
        <span>Time</span>
        <span>Price</span>
        <span>Qty</span>
        <span>Side</span>
      </div>
      <div className="tape">
        {snap.trades.map((t, i) => {
          const cls = t.aggressorSide === 'buy' ? 'b' : t.aggressorSide === 'sell' ? 's' : 'a';
          const color = cls === 'b' ? 'buy' : cls === 's' ? 'sell' : 'amber';
          return (
            <div key={keys[i]} className={`tape-row fresh ${cls}${t.own ? ' own' : ''}`}>
              <span className="muted">{fmtClock(t.time).slice(3)}</span>
              <span className={color}>{fmtPx(t.price, snap.tickSize)}</span>
              <span>{fmtQty(t.qty)}</span>
              <span className={color}>{t.own ? 'YOU ' : ''}{cls === 'b' ? 'BUY' : cls === 's' ? 'SELL' : 'AUCT'}</span>
            </div>
          );
        })}
      </div>
    </section>
  );
}
