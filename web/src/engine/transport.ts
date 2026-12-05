// Spec section 1: the UI talks to the engine only through EngineTransport, so the WASM worker, the
// pure-TS mock and a WebSocket fallback are interchangeable.
import type { Command, ScenarioId, Snapshot } from './protocol';
import { Market } from './mock/market';

export interface EngineTransport {
  send(cmd: Command): void;
  onSnapshot(cb: (s: Snapshot) => void): () => void; // returns unsubscribe
  dispose(): void;
}

const SNAPSHOT_MS = 33; // ~30 Hz

// Runs the TS fake market on the main thread (it is cheap) and emits batched snapshots.
export class MockTransport implements EngineTransport {
  private m: Market;
  private cbs = new Set<(s: Snapshot) => void>();
  private timer: ReturnType<typeof setInterval>;
  private lastReal = performance.now();
  private lastEmit = 0;
  private samples: { t: number; seq: number; cancels: number }[] = [];

  constructor(scenario: ScenarioId = 2) {
    this.m = new Market(scenario);
    this.timer = setInterval(() => this.tick(), 16);
  }

  private tick() {
    const now = performance.now();
    const dt = Math.min(100, now - this.lastReal);
    this.lastReal = now;
    const m = this.m;
    if (!m.paused) {
      // at most ~7 ms of matching per 16 ms tick so rendering keeps 60 fps; if the market cannot keep
      // up with the chosen speed, the simulated clock simply runs slower than requested
      const deadline = now + 7;
      if (m.speed === 'max') {
        while (performance.now() < deadline) for (let i = 0; i < 200; i++) m.processNext();
      } else {
        const target = m.clock + dt * 1e6 * m.speed;
        while (m.advanceTo(target, 500) === 500 && performance.now() < deadline);
      }
    }
    this.samples.push({ t: now, seq: m.seq, cancels: m.cancels });
    while (this.samples.length > 2 && this.samples[0].t < now - 1000) this.samples.shift();
    if (now - this.lastEmit >= SNAPSHOT_MS) this.emit(now);
  }

  private emit(now = performance.now()) {
    this.lastEmit = now;
    const a = this.samples[0];
    const b = this.samples[this.samples.length - 1];
    const span = a && b && b.t > a.t ? (b.t - a.t) / 1000 : 1;
    const snap = this.m.snapshot({
      msgsPerSec: a && b ? Math.round((b.seq - a.seq) / span) : 0,
      cancelsPerSec: a && b ? Math.round((b.cancels - a.cancels) / span) : 0,
    });
    for (const cb of this.cbs) cb(snap);
  }

  send(cmd: Command) {
    const m = this.m;
    switch (cmd.type) {
      case 'loadScenario':
      case 'restart': {
        const next = new Market(cmd.type === 'restart' ? m.scenario : cmd.scenario);
        next.speed = m.speed;
        next.inspectorOpen = m.inspectorOpen;
        next.tracing = m.tracing;
        next.paused = m.tracing;
        this.m = next;
        this.samples = [];
        break;
      }
      case 'setSpeed':
        m.speed = cmd.speed;
        break;
      case 'pause':
        m.paused = true;
        break;
      case 'resume':
        m.paused = false;
        m.travelSeq = null;
        break;
      case 'step':
        if (m.paused) m.step();
        break;
      case 'placeOrder':
        m.placeHuman(cmd.order);
        break;
      case 'cancelOrder':
        m.cancelHuman(cmd.id);
        break;
      case 'selectSymbol': {
        const i = m.syms.findIndex((s) => s.name === cmd.symbol);
        if (i >= 0) {
          m.selected = i;
          m.inspect = null;
          m.range = null;
        }
        break;
      }
      case 'setInspector':
        m.inspectorOpen = cmd.open;
        m.tracing = cmd.open && cmd.stepMode;
        if (m.tracing) m.paused = true;
        break;
      case 'inspectLevel':
        m.inspect = { side: cmd.side, price: cmd.price };
        break;
      case 'rangeQuery':
        m.range = cmd.fromT < 0 ? null : { fromT: cmd.fromT, toT: cmd.toT };
        break;
      case 'timeTravel':
        m.travelSeq = cmd.seq;
        break;
      case 'requestBenchmarks':
        break; // the benchmark view reads bench/results.json
    }
    this.emit();
  }

  onSnapshot(cb: (s: Snapshot) => void) {
    this.cbs.add(cb);
    return () => {
      this.cbs.delete(cb);
    };
  }

  dispose() {
    clearInterval(this.timer);
    this.cbs.clear();
  }
}

// The real engine: WASM `Simulation` inside a Web Worker, speaking the same protocol.
// Not wired yet; see worker.ts. Select it with ?engine=wasm once the worker answers.
export class WorkerTransport implements EngineTransport {
  private w = new Worker(new URL('./worker.ts', import.meta.url), { type: 'module' });
  private cbs = new Set<(s: Snapshot) => void>();

  constructor() {
    this.w.onmessage = (e: MessageEvent<Snapshot>) => {
      for (const cb of this.cbs) cb(e.data);
    };
  }

  send(cmd: Command) {
    this.w.postMessage(cmd);
  }

  onSnapshot(cb: (s: Snapshot) => void) {
    this.cbs.add(cb);
    return () => {
      this.cbs.delete(cb);
    };
  }

  dispose() {
    this.w.terminate();
    this.cbs.clear();
  }
}

export function createTransport(): EngineTransport {
  return new URLSearchParams(location.search).get('engine') === 'wasm' ? new WorkerTransport() : new MockTransport(2);
}
