import type { Command, MarketStatus, Snapshot, Speed, SymbolSummary } from '../engine/protocol';
import { fmtClock, fmtCountdown, fmtPct, fmtPx } from '../format';
import { useCanvas } from '../canvas/useCanvas';
import { drawSparkline } from '../canvas/sparkline';
import { theme } from '../theme';

const SPEEDS: Speed[] = [1, 10, 100, 'max'];

export function StatusBadge({ status, remainingNs }: { status: MarketStatus; remainingNs: number }) {
  if (status === 'OPEN') return <span className="badge open">OPEN</span>;
  if (status === 'HALTED') return <span className="badge halt">HALTED {fmtCountdown(remainingNs)}</span>;
  return (
    <span className="badge auction">
      {status} {fmtCountdown(remainingNs)}
    </span>
  );
}

function Spark({ s }: { s: SymbolSummary }) {
  const up = s.changePct >= 0;
  const ref = useCanvas((ctx, w, h) => {
    drawSparkline(ctx, w, h, s.sparkline, s.status === 'HALTED' ? theme.c.sell : up ? theme.c.buy : theme.c.sell);
  });
  return (
    <div className="spark">
      <canvas ref={ref} aria-hidden="true" />
    </div>
  );
}

export function TopBar({ snap, send, onTheme, onHelp, light }: { snap: Snapshot; send: (c: Command) => void; onTheme: () => void; onHelp: () => void; light: boolean }) {
  return (
    <header className="topbar">
      <div className="scenario">
        <span className="label">Scenario {snap.scenario.id}</span>
        <span className="name">{snap.scenario.name}</span>
      </div>
      <nav className="symbols" aria-label="Symbols">
        {snap.symbols.map((s) => (
          <button
            key={s.symbol}
            className="chip"
            aria-pressed={s.symbol === snap.selected}
            onClick={() => send({ type: 'selectSymbol', symbol: s.symbol })}
            title={`Show ${s.symbol}`}
          >
            <span className="sym">{s.symbol}</span>
            <span className="px num">{fmtPx(s.price, snap.tickSize)}</span>
            <span className={'chg num ' + (s.changePct >= 0 ? 'buy' : 'sell')}>{fmtPct(s.changePct)}</span>
            <span className="status">{s.status === 'OPEN' && <StatusBadge status="OPEN" remainingNs={0} />}</span>
            {s.status === 'OPEN' ? (
              <Spark s={s} />
            ) : (
              <span className="wide">
                <StatusBadge status={s.status} remainingNs={s.haltRemainingNs} />
              </span>
            )}
          </button>
        ))}
      </nav>
      <div className="controls">
        <div className="clock num" aria-label="Simulated clock">
          <small>{snap.paused ? 'paused' : 'sim clock'}</small>
          {fmtClock(snap.clockNs)}
        </div>
        <div className="seg" role="group" aria-label="Speed (S)">
          {SPEEDS.map((sp) => (
            <button key={sp} className="btn num" aria-pressed={snap.speed === sp} onClick={() => send({ type: 'setSpeed', speed: sp })}>
              {sp === 'max' ? 'MAX' : sp + '×'}
            </button>
          ))}
        </div>
        <button className="btn" style={{ minWidth: '6.5em' }} aria-pressed={snap.paused} onClick={() => send({ type: snap.paused ? 'resume' : 'pause' })} title="Space">
          {snap.paused ? '▶ Resume' : '❚❚ Pause'}
        </button>
        <button className="btn icon" onClick={onTheme} title={light ? 'Dark theme (L)' : 'Light theme for projectors (L)'} aria-label="Toggle theme">
          {light ? '☾' : '☀'}
        </button>
        <button className="btn icon" onClick={onHelp} title="Key map (?)" aria-label="Key map">
          ?
        </button>
      </div>
    </header>
  );
}
