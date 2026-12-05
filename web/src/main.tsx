import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';

// Phase 0 shell only. Phase 8 adds the EngineTransport, Web Worker + WASM engine and the UI.
function App() {
  return (
    <main style={{ fontFamily: 'system-ui, sans-serif', padding: 24 }}>
      <h1>Exchange Simulator</h1>
      <p>UI shell. The engine and live market view arrive in phase 8.</p>
    </main>
  );
}

createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <App />
  </StrictMode>,
);
