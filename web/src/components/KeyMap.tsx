export const KEYS: [string, string][] = [
  ['Space', 'Pause / resume'],
  ['→', 'Step one event (paused)'],
  ['1 – 6', 'Load scenario'],
  ['S', 'Cycle speed 1× 10× 100× max'],
  ['I', 'Inspector drawer'],
  ['T', 'Time-travel slider'],
  ['B', 'Benchmark view'],
  ['R', 'Restart scenario'],
  ['P', 'Presenter mode'],
  ['L', 'Light / dark theme'],
  ['?', 'This key map'],
  ['Esc', 'Close overlay'],
];

const SCENARIOS = ['Opening bell', 'Normal day', 'Flash crash', 'Fat finger', 'Cancel storm', 'Free play'];

export function KeyMap({ onClose }: { onClose: () => void }) {
  return (
    <div className="modal-back" onClick={onClose}>
      <div className="modal" role="dialog" aria-label="Key map" onClick={(e) => e.stopPropagation()}>
        <h2>Presenter keys</h2>
        <div className="keys">
          {KEYS.map(([k, v]) => (
            <span key={k} style={{ display: 'contents' }}>
              <kbd>{k}</kbd>
              <span>{v}</span>
            </span>
          ))}
        </div>
        <h2 style={{ marginTop: 18 }}>Scenarios</h2>
        <div className="keys">
          {SCENARIOS.map((s, i) => (
            <span key={s} style={{ display: 'contents' }}>
              <kbd>{i + 1}</kbd>
              <span>{s}</span>
            </span>
          ))}
        </div>
      </div>
    </div>
  );
}
