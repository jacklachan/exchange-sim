import { useEffect, useMemo, useRef, useState } from 'react';
import type { Command, FenwickView, InspectorPayload, Side, Snapshot, TraceStep } from '../engine/protocol';
import { useCanvas } from '../canvas/useCanvas';
import { Tween } from '../canvas/tween';
import { drawTree, heapNodes, rbNodes } from '../canvas/tree';
import { drawFifo } from '../canvas/fifo';
import { drawFenwick } from '../canvas/fenwick';
import { drawAuction } from '../canvas/auction';
import { text } from '../canvas/draw';
import { mono, reducedMotion, theme } from '../theme';
import { fmtPx } from '../format';

export type InspectorTab = 'levels' | 'fenwick' | 'heaps' | 'auction';
const TABS: { id: InspectorTab; label: string }[] = [
  { id: 'levels', label: 'Price levels' },
  { id: 'fenwick', label: 'Fenwick' },
  { id: 'heaps', label: 'Stop heaps' },
  { id: 'auction', label: 'Auction' },
];

const tabOf = (s: TraceStep): InspectorTab => (s.structure.endsWith('Fenwick') ? 'fenwick' : s.structure.endsWith('Stops') ? 'heaps' : 'levels');
const STEP_MS = 650;

// the spec's worked example: prefix(13) visits 13 (1101), 12 (1100), 8 (1000)
function exampleFenwick(): FenwickView {
  const values = [3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9, 3];
  const tree = values.map((_, k) => {
    const i = k + 1;
    let s = 0;
    for (let j = i - (i & -i) + 1; j <= i; j++) s += values[j - 1];
    return s;
  });
  return { side: 'buy', size: 16, basePrice: 1, offset: 1, tree, values, touched: [13, 12, 8], op: 'prefix(13)' };
}

function LevelsView({ ins, side, tick, focus, onNode }: { ins: InspectorPayload; side: Side; tick: number; focus: TraceStep | null; onNode: (price: number) => void }) {
  const tweens = useRef({ buy: new Tween(), sell: new Tween() });
  const fifoTween = useRef({ key: '', t: new Tween() });
  const hit = useRef<((x: number, y: number) => string | null) | null>(null);
  const tree = side === 'buy' ? ins.bidTree : ins.askTree;
  const treeName = side === 'buy' ? 'bidTree' : 'askTree';
  const rbFocus = focus && focus.structure === treeName ? focus.a : null;
  const ref = useCanvas((ctx, w, h, now) => {
    if (tree.root < 0) {
      text(ctx, 'No resting levels on this side.', w / 2, h / 2, mono(13), theme.c.muted, 'center');
      return;
    }
    const nodes = rbNodes(tree, tick, { focus: rbFocus, selected: ins.fifo && ins.fifo.side === side ? ins.fifo.price : null });
    const r = drawTree(ctx, { x: 0, y: 0, w, h }, nodes, tweens.current[side], now, side === 'buy' ? 'BEST BID' : 'BEST ASK');
    hit.current = r.hit;
    return r.animating;
  });
  const fifoKey = ins.fifo ? ins.fifo.side + ins.fifo.price : '';
  if (fifoTween.current.key !== fifoKey) fifoTween.current = { key: fifoKey, t: new Tween() };
  const fifoFocus = focus && (focus.op === 'fifoAppend' || focus.op === 'fifoUnlink') ? focus.a : null;
  const lookup = focus && focus.op === 'hashLookup' ? focus.a : null;
  const fifoRef = useCanvas((ctx, w, h, now) => drawFifo(ctx, w, h, now, ins.fifo, tick, fifoTween.current.t, fifoFocus, lookup));
  const bound = 2 * Math.log2(tree.levels + 1);
  return (
    <>
      <div className="canvas-wrap" style={{ flex: 1.7 }}>
        <canvas
          ref={ref}
          role="img"
          aria-label={`Red-black tree of ${side === 'buy' ? 'bid' : 'ask'} price levels, height ${tree.height}`}
          style={{ cursor: 'pointer' }}
          onClick={(e) => {
            const k = hit.current?.(e.nativeEvent.offsetX, e.nativeEvent.offsetY);
            if (k) onNode(Number(k));
          }}
        />
      </div>
      <div className="info num">
        height <b>{tree.height}</b> · log₂({tree.levels} levels) = {tree.levels ? Math.log2(tree.levels).toFixed(2) : '0'} · red-black bound 2·log₂(n+1) = {bound.toFixed(2)} · best price
        is a cached pointer, O(1)
      </div>
      <div className="canvas-wrap" style={{ flex: 'none', height: `calc(118px * var(--k))`, borderTop: '1px solid var(--line)' }}>
        <canvas ref={fifoRef} role="img" aria-label="FIFO queue of the selected price level" />
      </div>
    </>
  );
}

function FenwickPane({ f, tick, focusIdx }: { f: FenwickView; tick: number; focusIdx: number | null }) {
  const [example, setExample] = useState(false);
  const fv = example ? exampleFenwick() : f;
  const ref = useCanvas((ctx, w, h) => drawFenwick(ctx, w, h, fv, example ? null : focusIdx));
  const isPrefix = fv.op.startsWith('prefix');
  return (
    <>
      <div className="info num">
        <div>
          <b className="accent">{fv.op || 'no operation yet'}</b>
          {fv.touched.length > 0 && <> visits {fv.touched.map((i) => `${i} (${i.toString(2)})`).join(' → ')}</>}
        </div>
        <div className="muted">
          {isPrefix
            ? `${fv.touched.length} cells summed instead of scanning every price level; each step clears the lowest set bit (i -= i & -i).`
            : `A depth change climbs i += i & -i: ${fv.touched.length} cells updated out of ${fv.size}.`}{' '}
          {!example && `${fv.side === 'buy' ? 'Bid' : 'Ask'} side, index 1 = price ${fmtPx(fv.basePrice, tick)}.`}
        </div>
      </div>
      <div className="canvas-wrap">
        <canvas ref={ref} role="img" aria-label={`Fenwick tree, last operation ${fv.op}`} />
      </div>
      <div className="info">
        <button className="btn" aria-pressed={example} onClick={() => setExample(!example)}>
          {example ? 'Back to live tree' : 'Show the prefix(13) example'}
        </button>
      </div>
    </>
  );
}

function HeapsPane({ ins, tick, focus }: { ins: InspectorPayload; tick: number; focus: TraceStep | null }) {
  const tw = useRef({ buy: new Tween(), sell: new Tween() });
  const idx = (s: string) => {
    const out = new Set<number>();
    if (focus && focus.structure === s) {
      if (focus.op === 'heapSwap') (out.add(focus.a), out.add(focus.b));
      if (focus.op === 'heapPush') out.add(focus.a);
      if (focus.op === 'heapPop') out.add(0);
    }
    return out;
  };
  const ref = useCanvas((ctx, w, h, now) => {
    const half = w / 2;
    let anim = false;
    const pane = (x: number, title: string, hv: InspectorPayload['buyStops'], tween: Tween, focusSet: Set<number>, col: string) => {
      text(ctx, title, x + 12, 16, mono(13, 600), col);
      text(ctx, `${hv.items.length} stop${hv.items.length === 1 ? '' : 's'}`, x + half - 12, 16, mono(13), theme.c.muted, 'right');
      if (!hv.items.length) {
        text(ctx, 'empty', x + half / 2, h / 2, mono(13), theme.c.muted, 'center');
        return;
      }
      const r = drawTree(ctx, { x, y: 44, w: half, h: h - 44 }, heapNodes(hv, tick, focusSet), tween, now, hv.kind === 'min' ? 'MIN' : 'MAX');
      anim ||= r.animating;
    };
    pane(0, 'BUY STOPS · min-heap', ins.buyStops, tw.current.buy, idx('buyStops'), theme.c.buy);
    ctx.fillStyle = theme.c.line;
    ctx.fillRect(Math.round(half), 0, 1, h);
    pane(half, 'SELL STOPS · max-heap', ins.sellStops, tw.current.sell, idx('sellStops'), theme.c.sell);
    return anim;
  });
  return (
    <>
      <div className="canvas-wrap">
        <canvas ref={ref} role="img" aria-label={`Stop heaps: ${ins.buyStops.items.length} buy stops, ${ins.sellStops.items.length} sell stops`} />
      </div>
      <div className="info">
        Buy stops trigger when the last trade rises to the stop, so the lowest stop is on top (min-heap); sell stops trigger on the way down, so the highest is on top (max-heap). Peek is O(1); each
        trigger is a pop with sift-down, O(log S). Array layout: children of i at 2i+1 and 2i+2.
      </div>
    </>
  );
}

function AuctionPane({ snap }: { snap: Snapshot }) {
  const a = snap.auction;
  const ref = useCanvas((ctx, w, h) => {
    if (a) drawAuction(ctx, w, h, a, snap.tickSize);
  });
  if (!a)
    return (
      <div className="info" style={{ borderTop: 0 }}>
        No call auction on {snap.selected} right now. Press <kbd>1</kbd> for the opening bell, or <kbd>3</kbd> for a flash crash whose halt reopens through an auction.
      </div>
    );
  return (
    <>
      <div className="canvas-wrap">
        <canvas ref={ref} role="img" aria-label={`Auction curves. ${a.tieBreak}`} />
      </div>
      <div className="info">
        <div>
          <b className="amber">{a.clearingPrice !== null ? `Clearing price ${fmtPx(a.clearingPrice, snap.tickSize)}` : 'No clearing price yet'}</b> · {a.tieBreak}
        </div>
        <div className="muted">
          Demand(p) is a suffix sum on the bid Fenwick tree, supply(p) a prefix sum on the ask tree: two O(log P) queries per candidate price. Rule: maximum volume, then minimum imbalance, then the
          lowest price.
        </div>
      </div>
    </>
  );
}

export function Inspector({
  snap,
  send,
  open,
  stepMode,
  setStepMode,
  tab,
  setTab,
  onClose,
}: {
  snap: Snapshot;
  send: (c: Command) => void;
  open: boolean;
  stepMode: boolean;
  setStepMode: (b: boolean) => void;
  tab: InspectorTab;
  setTab: (t: InspectorTab) => void;
  onClose: () => void;
}) {
  const ins = snap.inspector;
  const [side, setSide] = useState<Side>('sell');
  const [stepIdx, setStepIdx] = useState(-1);
  const trace = useMemo(() => ins?.trace ?? [], [ins?.traceSeq, ins?.trace.length]);
  const traceSeq = ins?.traceSeq ?? 0;

  // step mode: walk through the last event's trace one step at a time
  useEffect(() => {
    if (!stepMode || !trace.length || reducedMotion()) {
      setStepIdx(-1);
      return;
    }
    setStepIdx(0);
    let i = 0;
    const id = setInterval(() => {
      i++;
      if (i >= trace.length) clearInterval(id);
      else setStepIdx(i);
    }, STEP_MS);
    return () => clearInterval(id);
  }, [traceSeq, stepMode, trace]);

  const focus = stepIdx >= 0 ? trace[stepIdx] ?? null : null;
  useEffect(() => {
    if (!focus) return;
    setTab(tabOf(focus));
    if (focus.structure === 'bidTree') setSide('buy');
    if (focus.structure === 'askTree') setSide('sell');
  }, [focus, setTab]);

  const listRef = useRef<HTMLOListElement>(null);
  useEffect(() => {
    listRef.current?.querySelector('.cur')?.scrollIntoView({ block: 'nearest' });
  }, [stepIdx]);

  const touched = new Set(trace.map(tabOf));
  return (
    <aside className={'drawer' + (open ? ' open' : '')} aria-label="Data-structure inspector" aria-hidden={!open}>
      <div className="panel-head">
        <span className="title">Inspector</span>
        <span>{snap.selected}</span>
        <span className="spacer" />
        <button className="btn" aria-pressed={stepMode} onClick={() => setStepMode(!stepMode)} title="Pause and process one event per → key, animating each structure change">
          Step mode {stepMode ? 'on' : 'off'}
        </button>
        <button className="btn icon" onClick={onClose} aria-label="Close inspector (I)" title="Close (I)">
          ×
        </button>
      </div>
      <div className="tabs" role="tablist">
        {TABS.map((t) => (
          <button key={t.id} role="tab" aria-selected={tab === t.id} className="btn" aria-pressed={tab === t.id} onClick={() => setTab(t.id)}>
            {t.label}
            {stepMode && touched.has(t.id) && <span className="dot" />}
            {t.id === 'auction' && snap.auction && <span className="dot" style={{ background: 'var(--amber)' }} />}
          </button>
        ))}
        <span style={{ flex: 1 }} />
        {tab === 'levels' && (
          <div className="seg" role="group" aria-label="Tree side">
            <button className="btn" aria-pressed={side === 'buy'} onClick={() => setSide('buy')}>
              Bids
            </button>
            <button className="btn" aria-pressed={side === 'sell'} onClick={() => setSide('sell')}>
              Asks
            </button>
          </div>
        )}
      </div>
      <div className="body">
        {!ins ? (
          <div className="info">Waiting for the engine…</div>
        ) : tab === 'levels' ? (
          <LevelsView ins={ins} side={side} tick={snap.tickSize} focus={focus} onNode={(price) => send({ type: 'inspectLevel', side, price })} />
        ) : tab === 'fenwick' ? (
          <FenwickPane f={ins.fenwick} tick={snap.tickSize} focusIdx={focus && focus.op === 'fenwickVisit' ? focus.a : null} />
        ) : tab === 'heaps' ? (
          <HeapsPane ins={ins} tick={snap.tickSize} focus={focus} />
        ) : (
          <AuctionPane snap={snap} />
        )}
      </div>
      {stepMode && (
        <div className="trace" aria-live="polite">
          <div className="hint" style={{ padding: '2px 12px 4px' }}>
            {snap.paused ? (
              <>
                Event #{traceSeq.toLocaleString('en-US')}: {trace.length ? `${trace.length} structure steps` : `did not touch ${snap.selected}'s structures`} · press <kbd>→</kbd> for the next event
              </>
            ) : (
              'Running: press Space to pause, then → to step'
            )}
          </div>
          <ol ref={listRef}>
            {trace.map((s, i) => (
              <li key={i} className={i === stepIdx ? 'cur' : ''}>
                {String(i + 1).padStart(2, ' ')}. [{s.structure}] {s.note || `${s.op} ${s.a}${s.b ? ' ' + s.b : ''}`}
              </li>
            ))}
          </ol>
        </div>
      )}
    </aside>
  );
}
