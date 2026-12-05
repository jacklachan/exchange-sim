import { useEffect, useState } from 'react';
import type { BenchResults, Command } from '../engine/protocol';
import { useCanvas } from '../canvas/useCanvas';
import { benchColors, drawBench } from '../canvas/bench';

type Workload = BenchResults['workloads'][number];
const pretty = (s: string) => s.replace(/_/g, ' ');

function BenchChart({ wl }: { wl: Workload }) {
  const ref = useCanvas((ctx, w, h) => drawBench(ctx, w, h, wl));
  return (
    <div className="canvas-wrap">
      <canvas ref={ref} role="img" aria-label={`Benchmark ${wl.name}: ` + wl.structures.map((s) => `${s.name} p50 ${s.p50} ns, p99 ${s.p99} ns`).join('; ')} />
    </div>
  );
}

export function BenchmarkView({ send, onClose }: { send: (c: Command) => void; onClose: () => void }) {
  const [data, setData] = useState<BenchResults | null>(null);
  const [error, setError] = useState('');
  useEffect(() => {
    send({ type: 'requestBenchmarks' });
    fetch(import.meta.env.BASE_URL + 'bench/results.json')
      .then((r) => (r.ok ? r.json() : Promise.reject(new Error(`HTTP ${r.status}`))))
      .then(setData)
      .catch((e: Error) => setError(e.message));
  }, [send]);
  const cols = benchColors();
  const general = data ? Object.entries(data.notes).filter(([k]) => !data.workloads.some((w) => w.name === k) && !k.startsWith('_')) : [];
  return (
    <div className="overlay" role="dialog" aria-label="Benchmarks">
      <div className="panel-head" style={{ background: 'var(--panel)', position: 'sticky', top: 0, zIndex: 1 }}>
        <span className="title">Benchmarks</span>
        <span className="hint">pre-computed native runs · bench/results.json{data?.generated ? ' · ' + data.generated : ''}</span>
        {data?.notes._status && <span className="badge auction">{data.notes._status}</span>}
        <span className="spacer" />
        <button className="btn icon" onClick={onClose} aria-label="Close benchmarks (B)" title="Close (B)">
          ×
        </button>
      </div>
      {error && <div className="info">Could not load bench/results.json: {error}</div>}
      {data && (
        <>
          <div className="bench-grid">
            {data.workloads.map((wl) => (
              <section key={wl.name} className="bench-card">
                <div className="panel-head">
                  <span className="title">{pretty(wl.name)}</span>
                  <span className="spacer" />
                  <span className="legend hint">
                    {wl.structures.map((s, i) => (
                      <span key={s.name}>
                        <i style={{ background: cols[i % cols.length] }} />
                        {pretty(s.name)}
                      </span>
                    ))}
                  </span>
                </div>
                {wl.description && <p className="muted" style={{ paddingTop: 8, paddingBottom: 0 }}>{wl.description}</p>}
                <BenchChart wl={wl} />
                <p>{data.notes[wl.name] ?? ''}</p>
              </section>
            ))}
          </div>
          <div className="bench-grid">
            {general.map(([k, v]) => (
              <section key={k} className="bench-card">
                <div className="panel-head">
                  <span className="title">{pretty(k)}</span>
                </div>
                <p>{v}</p>
              </section>
            ))}
            {data.machine && (
              <section className="bench-card">
                <div className="panel-head">
                  <span className="title">Machine</span>
                </div>
                <p className="num">{data.machine}</p>
              </section>
            )}
          </div>
        </>
      )}
    </div>
  );
}
