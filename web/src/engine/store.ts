// Latest snapshot from the transport. DOM panels re-render on it (~30 Hz); canvases draw it in rAF.
import { useSyncExternalStore } from 'react';
import type { Snapshot } from './protocol';

let latest: Snapshot | null = null;
const subs = new Set<() => void>();

export function setSnapshot(s: Snapshot) {
  latest = s;
  for (const f of subs) f();
}

export const getSnapshot = () => latest;

function subscribe(f: () => void) {
  subs.add(f);
  return () => {
    subs.delete(f);
  };
}

export const useSnapshot = () => useSyncExternalStore(subscribe, getSnapshot);
