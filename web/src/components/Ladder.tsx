import { useRef, useState } from 'react';
import type { Side, Snapshot } from '../engine/protocol';
import { useCanvas } from '../canvas/useCanvas';
import { drawLadder, type FlashState, type LadderGeom } from '../canvas/ladder';
import { fmtQty } from '../format';

export function Ladder({ snap, inspected, onPick }: { snap: Snapshot; inspected: { side: Side; price: number } | null; onPick: (l: { side: Side; price: number }) => void }) {
  const flash = useRef<FlashState>({ qty: new Map(), at: new Map() });
  const sym = useRef(snap.selected);
  if (sym.current !== snap.selected) {
    flash.current = { qty: new Map(), at: new Map() }; // no flash storm on symbol switch
    sym.current = snap.selected;
  }
  const geom = useRef<LadderGeom | null>(null);
  const [hoverY, setHoverY] = useState<number | null>(null);
  const tt = snap.timeTravel;
  const travel = tt.seq !== null && tt.book !== null;
  const book = travel ? tt.book! : snap.book;
  const status = snap.symbols.find((s) => s.symbol === snap.selected)?.status ?? 'OPEN';

  const ref = useCanvas((ctx, w, h, now) => {
    const r = drawLadder(ctx, w, h, now, book, snap.tickSize, flash.current, { hoverY, inspected, auction: status !== 'OPEN', detectChanges: !travel });
    geom.current = r.geom;
    return r.animating;
  });

  const bidQty = book.bids.reduce((a, l) => a + l.qty, 0);
  const askQty = book.asks.reduce((a, l) => a + l.qty, 0);

  return (
    <section className="panel area-ladder" aria-label="Order book">
      <div className="panel-head">
        <span className="title">Book</span>
        <span>{snap.selected}</span>
        <span className="spacer" />
        {travel ? (
          <span className="badge cyan num">seq {tt.seq!.toLocaleString('en-US')}</span>
        ) : (
          <span className="num hint">
            <span className="buy">{fmtQty(bidQty)}</span> / <span className="sell">{fmtQty(askQty)}</span>
          </span>
        )}
      </div>
      <div className="canvas-wrap">
        <canvas
          ref={ref}
          role="img"
          aria-label={`Order book ladder for ${snap.selected}: ${book.bids.length} bid levels, ${book.asks.length} ask levels`}
          style={{ cursor: 'pointer' }}
          onMouseMove={(e) => setHoverY(e.nativeEvent.offsetY)}
          onMouseLeave={() => setHoverY(null)}
          onClick={(e) => {
            const l = geom.current?.rowAt(e.nativeEvent.offsetY);
            if (l) onPick(l);
          }}
        />
      </div>
    </section>
  );
}
