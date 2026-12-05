import { useEffect, useRef } from 'react';
import type { Command, Snapshot } from '../engine/protocol';

// Slider over the event sequence; the ladder shows the book as it was at that event.
export function TimeTravel({ snap, send, onClose }: { snap: Snapshot; send: (c: Command) => void; onClose: () => void }) {
  const tt = snap.timeTravel;
  const input = useRef<HTMLInputElement>(null);
  useEffect(() => {
    send({ type: 'pause' });
    send({ type: 'timeTravel', seq: snap.seq });
    input.current?.focus();
    return () => send({ type: 'timeTravel', seq: null });
  }, []); // run once per open: pause, jump to now, return to live on close

  const seq = tt.seq ?? tt.maxSeq;
  const back = tt.maxSeq - seq;
  return (
    <div className="travel">
      <span className="badge cyan">TIME TRAVEL</span>
      <input
        ref={input}
        type="range"
        min={tt.minSeq}
        max={tt.maxSeq}
        value={seq}
        aria-label="Event sequence number"
        onChange={(e) => send({ type: 'timeTravel', seq: Number(e.target.value) })}
      />
      <span className="num" style={{ minWidth: '15ch', textAlign: 'right' }}>
        seq {seq.toLocaleString('en-US')}
        <span className="muted"> {back > 0 ? `(−${back.toLocaleString('en-US')})` : '(now)'}</span>
      </span>
      <button className="btn" onClick={onClose} title="Back to live (T)">
        Live
      </button>
    </div>
  );
}
