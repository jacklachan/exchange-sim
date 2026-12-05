// One shared requestAnimationFrame loop for every canvas. A canvas redraws only when its draw
// function changed (React re-rendered it with new data), it was resized, the theme changed, or its
// last draw asked for another frame (an animation in progress).
import { useEffect, useRef } from 'react';
import { theme } from '../theme';

export type DrawFn = (ctx: CanvasRenderingContext2D, w: number, h: number, now: number) => boolean | void;

const frames = new Set<(now: number) => void>();
let raf = 0;
function loop(now: number) {
  for (const f of frames) f(now);
  raf = frames.size ? requestAnimationFrame(loop) : 0;
}
function addFrame(f: (now: number) => void) {
  frames.add(f);
  if (!raf) raf = requestAnimationFrame(loop);
  return () => {
    frames.delete(f);
  };
}

export function useCanvas(draw: DrawFn) {
  const ref = useRef<HTMLCanvasElement>(null);
  const drawRef = useRef(draw);
  drawRef.current = draw;

  useEffect(() => {
    const canvas = ref.current!;
    const ctx = canvas.getContext('2d')!;
    let w = 0,
      h = 0,
      resized = true,
      lastDraw: DrawFn | null = null,
      lastTheme = -1,
      animating = false;
    const ro = new ResizeObserver(([e]) => {
      w = e.contentRect.width;
      h = e.contentRect.height;
      resized = true;
    });
    ro.observe(canvas);
    const stop = addFrame((now) => {
      const d = drawRef.current;
      if (!resized && !animating && d === lastDraw && lastTheme === theme.version) return;
      if (w < 2 || h < 2) return;
      const dpr = window.devicePixelRatio || 1;
      if (resized) {
        canvas.width = Math.round(w * dpr);
        canvas.height = Math.round(h * dpr);
        resized = false;
      }
      lastDraw = d;
      lastTheme = theme.version;
      ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      ctx.clearRect(0, 0, w, h);
      animating = !!d(ctx, w, h, now);
    });
    return () => {
      stop();
      ro.disconnect();
    };
  }, []);

  return ref;
}
