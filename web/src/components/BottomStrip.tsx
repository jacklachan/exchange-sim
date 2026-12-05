import type { Command, OrderType, Snapshot } from '../engine/protocol';
import { fmtMoney, fmtNs, fmtPct, fmtPx, fmtQty, fmtRate } from '../format';

const SHORT: Record<OrderType, string> = { limit: 'LMT', market: 'MKT', ioc: 'IOC', fok: 'FOK', iceberg: 'ICE', stop: 'STP', stopLimit: 'STL' };

export function BottomStrip({ snap, send }: { snap: Snapshot; send: (c: Command) => void }) {
  const tick = snap.tickSize;
  const maxMove = Math.max(0.5, ...snap.movers.map((m) => Math.abs(m.changePct)));
  const lb = snap.leaderboard;
  const top = lb.rows.slice(0, lb.humanRank <= 5 ? 6 : 5);
  const you = lb.rows.find((r) => r.human)!;
  const acct = snap.account;
  const pos = acct.holdings.find((h) => h.symbol === snap.selected);
  const st = snap.stats;
  const log2 = st.levels > 0 ? Math.log2(st.levels) : 0;

  return (
    <div className="area-bottom">
      <section className="card" aria-label="Top movers">
        <div className="panel-head">
          <span className="title">Top movers</span>
          <span className="spacer" />
          <span className="hint">indexed heap</span>
        </div>
        <div className="rows">
          {snap.movers.map((m) => (
            <div key={m.symbol} className="row" style={{ gridTemplateColumns: '3.6em 1fr 5.2em' }}>
              <span>{m.symbol}</span>
              <span>
                <div className="moverbar" style={{ width: `${(Math.abs(m.changePct) / maxMove) * 100}%`, background: m.changePct >= 0 ? 'var(--buy)' : 'var(--sell)' }} />
              </span>
              <span className={'num r ' + (m.changePct >= 0 ? 'buy' : 'sell')}>{fmtPct(m.changePct)}</span>
            </div>
          ))}
        </div>
      </section>

      <section className="card" aria-label="Leaderboard">
        <div className="panel-head">
          <span className="title">Leaderboard</span>
          <span className="spacer" />
          <span className="hint num">
            you #{lb.humanRank} of {lb.traders}
          </span>
        </div>
        <div className="rows">
          {[...top, ...(lb.humanRank > 5 ? [you] : [])].map((r) => (
            <div key={r.name} className={'row' + (r.human ? ' you' : '')} style={{ gridTemplateColumns: '2em 1fr auto' }}>
              <span className="num muted">{r.rank}</span>
              <span>{r.human ? 'You' : r.name}</span>
              <span className={'num r ' + (r.pnl >= 0 ? 'buy' : 'sell')}>{fmtMoney(r.pnl, tick, true)}</span>
            </div>
          ))}
        </div>
      </section>

      <section className="card" aria-label="Your account">
        <div className="panel-head">
          <span className="title">Account</span>
          <span className="spacer" />
          <span className={'num ' + (acct.pnl >= 0 ? 'buy' : 'sell')} style={{ letterSpacing: 0 }}>
            P&amp;L {fmtMoney(acct.pnl, tick, true)}
          </span>
        </div>
        <div className="rows" style={{ overflowY: 'auto' }}>
          <div className="row" style={{ gridTemplateColumns: '1fr auto' }}>
            <span className="muted">Cash</span>
            <span className="num r">{fmtMoney(acct.cash, tick)}</span>
          </div>
          <div className="row" style={{ gridTemplateColumns: '1fr auto' }}>
            <span className="muted">Buying power</span>
            <span className="num r">{fmtMoney(acct.cash - acct.reservedCash, tick)}</span>
          </div>
          <div className="row" style={{ gridTemplateColumns: 'auto 1fr auto' }}>
            <span className="muted">{snap.selected}</span>
            <span className="num">
              {fmtQty(pos?.qty ?? 0)} sh{pos && pos.reserved > 0 ? ` (${fmtQty(pos.reserved)} locked)` : ''}
            </span>
            <span className="muted">{acct.openOrders.length} open</span>
          </div>
          {acct.openOrders.map((o) => (
            <div key={o.id} className="row" style={{ gridTemplateColumns: '3.4em 3.6em 1fr auto' }}>
              <span className={o.side === 'buy' ? 'buy' : 'sell'}>{o.side === 'buy' ? 'BUY' : 'SELL'}</span>
              <span className="muted">{SHORT[o.type]}</span>
              <span className="num">
                {o.symbol} {fmtQty(o.qty)}
                {o.price ? ' @ ' + fmtPx(o.price, tick) : ''}
                {o.stopPrice ? ' stop ' + fmtPx(o.stopPrice, tick) : ''}
              </span>
              <button className="x" title={`Cancel order ${o.id}`} aria-label={`Cancel order ${o.id}`} onClick={() => send({ type: 'cancelOrder', id: o.id })}>
                ×
              </button>
            </div>
          ))}
        </div>
      </section>

      <section className="card" aria-label="Engine stats">
        <div className="panel-head">
          <span className="title">Engine</span>
        </div>
        <div className="stats">
          <div className="stat">
            <div className="k">msgs/s</div>
            <div className="v">{fmtRate(st.msgsPerSec)}</div>
          </div>
          <div className="stat">
            <div className="k">cancels/s</div>
            <div className="v">{fmtRate(st.cancelsPerSec)}</div>
          </div>
          <div className="stat">
            <div className="k">p50 / p99</div>
            <div className="v">
              {fmtNs(st.p50Ns)} <span className="muted">/</span> {fmtNs(st.p99Ns)}
            </div>
          </div>
          <div className="stat">
            <div className="k">resting</div>
            <div className="v">{fmtQty(st.restingOrders)}</div>
          </div>
          <div className="stat" style={{ gridColumn: '1 / 3' }}>
            <div className="k">tree height vs log₂ levels</div>
            <div className="v">
              {st.treeHeight} <span className="muted">vs</span> {log2.toFixed(2)} <span className="muted hint">({st.levels} levels)</span>
            </div>
          </div>
        </div>
      </section>
    </div>
  );
}
