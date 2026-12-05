// Web Worker host for the WASM engine (spec section 3). STUB: the Emscripten build of the C++
// `Simulation` facade is wired in a later step. The contract is protocol.ts:
//   main -> worker: Command          worker -> main: Snapshot, about 30 per second
//
// Wiring plan:
//   1. import the Emscripten module factory (e.g. `import createEngine from './wasm/engine.js'`).
//   2. On each Command call the matching Simulation method (loadScenario, setSpeed, step, ...).
//   3. Run the simulation in slices from a setTimeout loop at the chosen speed.
//   4. Every ~33 ms build a Snapshot (the engine fills the analytics, inspector and time-travel parts)
//      and postMessage it. Record traces only while the inspector is in step mode.
import type { Command } from './protocol';

self.onmessage = (e: MessageEvent<Command>) => {
  void e.data; // not implemented yet: the main thread uses MockTransport unless ?engine=wasm
};
