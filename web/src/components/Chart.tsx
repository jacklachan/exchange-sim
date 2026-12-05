import { useRef, useState, type ReactNode } from 'react';
import type { AuctionView, Command, Snapshot } from '../engine/protocol';
import { useCanvas } from '../canvas/useCanvas';
import { drawChart, type ChartGeom } from '../canvas/candles';
import { drawAuction } from '../canvas/auction';
import { fmtCountdown } from '../format';

function AuctionPop({ a, tick }: { a: AuctionView; tick: number }) {
  const ref = useCanvas((ctx, w, h) => drawAuction(ctx, w, h, a, tick));
  return (
    <div className="auction-pop" role="img" aria-label={`Auction curves for ${a.symbol}. ${a.tieBreak}`}>
      <div className="panel-head">
        <span className="amber">Call auction</span>
        <span className="spacer" />
        <span className="hint">Fenwick prefix / suffix sums</span>
      </div>
      <div className="canvas-wrap">
        <canvas ref={ref} />
      </div>
      <div className="tie">{a.tieBreak}</div>
    </div>
  );
}

export function Chart({ snap, send, children }: { snap: Snapshot; send: (c: Command) => void; children?: ReactNode }) {
  const geom = useRef<ChartGeom | null>(null);
  const [drag, setDrag] = useState<{ a: number; b: number } | null>(null);
  const [hoverX, setHoverX] = useState<number | null>(null);
  const ref = useCanvas((ctx, w, h) => {
    geom.current = drawChart(ctx, w, h, snap, { drag, hoverX });
  });
  const sym = snap.symbols.find((s) => s.symbol === snap.selected)!;
  const tAt = (x: number) => geom.current?.tAt(x) ?? null;

  return (
    <section className="panel area-chart" aria-label="Price chart">
      <div className="panel-head">
        <span className="title">Chart</span>
        <span>{snap.selected}</span>
        <span className="hint num">{snap.candleNs / 1e9}s candles</span>
        <span className="spacer" />
        <span className="hint">drag to query a range's high / low · click to clear</span>
      </div>
      <div className="canvas-wrap">
        <canvas
          ref={ref}
          role="img"
          aria-label={`Candlestick chart for ${snap.selected}`}
          style={{ cursor: 'crosshair' }}
          onMouseDown={(e) => {
            const t = tAt(e.nativeEvent.offsetX);
            if (t !== null) setDrag({ a: t, b: t });
          }}
          onMouseMove={(e) => {
            setHoverX(e.nativeEvent.offsetX);
            if (drag) {
              const t = tAt(e.nativeEvent.offsetX);
              if (t !== null && t !== drag.b) setDrag({ ...drag, b: t });
            }
          }}
          onMouseLeave={() => setHoverX(null)}
          onMouseUp={() => {
            if (!drag) return;
            if (drag.a === drag.b) send({ type: 'rangeQuery', fromT: -1, toT: -1 });
            else send({ type: 'rangeQuery', fromT: Math.min(drag.a, drag.b), toT: Math.max(drag.a, drag.b) });
            setDrag(null);
          }}
        />
        {sym.status === 'HALTED' && <div className="banner halt">HALTED · {sym.symbol} · reopening auction in {fmtCountdown(sym.haltRemainingNs)}</div>}
        {(sym.status === 'PRE-OPEN' || sym.status === 'AUCTION') && (
          <div className="banner auction">
            {sym.status} · {sym.symbol} · {sym.status === 'AUCTION' ? 'uncross' : 'opening auction'} in {fmtCountdown(sym.haltRemainingNs)}
          </div>
        )}
        {snap.auction && <AuctionPop a={snap.auction} tick={snap.tickSize} />}
      </div>
      {children}
    </section>
  );
}
