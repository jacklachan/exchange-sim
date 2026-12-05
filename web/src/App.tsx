import { useCallback, useEffect, useRef, useState } from 'react';
import type { Command, ScenarioId, Side, Speed } from './engine/protocol';
import { createTransport, type EngineTransport } from './engine/transport';
import { setSnapshot, useSnapshot } from './engine/store';
import { refreshTheme } from './theme';
import { TopBar } from './components/TopBar';
import { Ladder } from './components/Ladder';
import { Chart } from './components/Chart';
import { Tape } from './components/Tape';
import { OrderEntry, type Prefill } from './components/OrderEntry';
import { BottomStrip } from './components/BottomStrip';
import { Inspector, type InspectorTab } from './components/Inspector';
import { TimeTravel } from './components/TimeTravel';
import { BenchmarkView } from './components/BenchmarkView';
import { KeyMap } from './components/KeyMap';

const SPEEDS: Speed[] = [1, 10, 100, 'max'];

export function App() {
  const snap = useSnapshot();
  const [transport, setTransport] = useState<EngineTransport | null>(null);
  useEffect(() => {
    const t = createTransport();
    const off = t.onSnapshot(setSnapshot);
    setTransport(t);
    return () => {
      off();
      t.dispose();
    };
  }, []);
  const send = useCallback((c: Command) => transport?.send(c), [transport]);

  const [light, setLight] = useState(false);
  const [presenter, setPresenter] = useState(false);
  const [inspector, setInspector] = useState(false);
  const [stepMode, setStepMode] = useState(false);
  const [tab, setTab] = useState<InspectorTab>('levels');
  const [travel, setTravel] = useState(false);
  const [bench, setBench] = useState(false);
  const [keymap, setKeymap] = useState(false);
  const [prefill, setPrefill] = useState<Prefill | null>(null);
  const [picked, setPicked] = useState<{ side: Side; price: number } | null>(null);

  useEffect(() => {
    document.documentElement.dataset.theme = light ? 'light' : 'dark';
    refreshTheme(presenter ? 1.2 : 1);
  }, [light, presenter]);
  useEffect(() => {
    document.fonts?.ready.then(() => refreshTheme()); // redraw canvases once the bundled fonts are in
  }, []);
  useEffect(() => {
    send({ type: 'setInspector', open: inspector, stepMode: inspector && stepMode });
  }, [inspector, stepMode, send]);
  useEffect(() => setPicked(null), [snap?.selected]);

  const loadScenario = (id: ScenarioId) => {
    setTravel(false);
    setPrefill(null);
    send({ type: 'loadScenario', scenario: id });
  };

  // presenter keys (spec 6.4); ignored while typing in a form field
  const keyRef = useRef<(e: KeyboardEvent) => void>(() => {});
  keyRef.current = (e: KeyboardEvent) => {
    if (!snap || e.ctrlKey || e.metaKey || e.altKey) return;
    const el = e.target as HTMLElement;
    const typing = el.tagName === 'INPUT' || el.tagName === 'TEXTAREA' || el.tagName === 'SELECT';
    if (e.key === 'Escape') {
      if (keymap) setKeymap(false);
      else if (bench) setBench(false);
      else if (travel) setTravel(false);
      else if (inspector) setInspector(false);
      else return;
      e.preventDefault();
      return;
    }
    if (typing && !(el as HTMLInputElement).type?.startsWith('range')) return;
    const k = e.key.length === 1 ? e.key.toLowerCase() : e.key;
    if (typing && k !== ' ' && k.length === 1 && !'sitbrpl?'.includes(k)) return;
    switch (k) {
      case ' ':
        if (stepMode && snap.paused) setStepMode(false);
        send({ type: snap.paused ? 'resume' : 'pause' });
        if (snap.paused) setTravel(false);
        break;
      case 'ArrowRight':
        if (typing) return;
        if (snap.paused) send({ type: 'step' });
        break;
      case '1':
      case '2':
      case '3':
      case '4':
      case '5':
      case '6':
        loadScenario(Number(k) as ScenarioId);
        break;
      case 's':
        send({ type: 'setSpeed', speed: SPEEDS[(SPEEDS.indexOf(snap.speed) + 1) % SPEEDS.length] });
        break;
      case 'i':
        setInspector(!inspector);
        break;
      case 't':
        setTravel(!travel);
        break;
      case 'b':
        setBench(!bench);
        break;
      case 'r':
        setTravel(false);
        send({ type: 'restart' });
        break;
      case 'p':
        setPresenter(!presenter);
        break;
      case 'l':
        setLight(!light);
        break;
      case '?':
        setKeymap(!keymap);
        break;
      default:
        return;
    }
    e.preventDefault(); // also stops Space from clicking a focused button a second time
  };
  useEffect(() => {
    const h = (e: KeyboardEvent) => keyRef.current(e);
    window.addEventListener('keydown', h);
    return () => window.removeEventListener('keydown', h);
  }, []);

  if (!snap) return <div className="app" />;

  const inspected = inspector && snap.inspector?.fifo ? { side: snap.inspector.fifo.side, price: snap.inspector.fifo.price } : picked;
  return (
    <div className={'app' + (presenter ? ' presenter' : '')}>
      <TopBar snap={snap} send={send} light={light} onTheme={() => setLight(!light)} onHelp={() => setKeymap(true)} />
      <main className="main">
        <Ladder
          snap={snap}
          inspected={inspected}
          onPick={(l) => {
            setPicked(l);
            setPrefill({ price: l.price, side: l.side === 'sell' ? 'buy' : 'sell', n: performance.now() });
            send({ type: 'inspectLevel', side: l.side, price: l.price });
          }}
        />
        <Chart snap={snap} send={send}>
          {travel && <TimeTravel snap={snap} send={send} onClose={() => setTravel(false)} />}
        </Chart>
        <div className="area-right">
          <Tape snap={snap} />
          {!presenter && <OrderEntry snap={snap} send={send} prefill={prefill} />}
        </div>
        <BottomStrip snap={snap} send={send} />
        <Inspector snap={snap} send={send} open={inspector} stepMode={stepMode} setStepMode={setStepMode} tab={tab} setTab={setTab} onClose={() => setInspector(false)} />
        {bench && <BenchmarkView send={send} onClose={() => setBench(false)} />}
      </main>
      {keymap && <KeyMap onClose={() => setKeymap(false)} />}
    </div>
  );
}
