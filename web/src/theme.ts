// Canvas code cannot read CSS variables per pixel, so the tokens in styles.css are copied here
// whenever the theme or presenter scale changes. `version` tells canvases to redraw.

const TOKENS = ['bg', 'panel', 'panel2', 'line', 'text', 'muted', 'buy', 'sell', 'accent', 'amber', 'rbRed', 'rbBlack', 'cat1', 'cat2', 'cat3'] as const;
export type Colors = Record<(typeof TOKENS)[number], string>;

export const theme = {
  c: {} as Colors,
  scale: 1, // presenter mode enlarges canvas text too
  version: 0,
};

const cssName = (t: string) => '--' + t.replace(/[A-Z]/g, (m) => '-' + m.toLowerCase());

export function refreshTheme(scale = theme.scale) {
  const cs = getComputedStyle(document.documentElement);
  const c = {} as Colors;
  for (const t of TOKENS) c[t] = cs.getPropertyValue(cssName(t)).trim();
  theme.c = c;
  theme.scale = scale;
  theme.version++;
}

export const mono = (px: number, weight = 400) => `${weight} ${Math.round(px * theme.scale)}px "JetBrains Mono", ui-monospace, monospace`;
export const sans = (px: number, weight = 500) => `${weight} ${Math.round(px * theme.scale)}px "Space Grotesk", system-ui, sans-serif`;

export function alpha(hex: string, a: number) {
  const n = parseInt(hex.slice(1), 16);
  return `rgba(${(n >> 16) & 255},${(n >> 8) & 255},${n & 255},${a})`;
}

const motionQuery = typeof matchMedia === 'function' ? matchMedia('(prefers-reduced-motion: reduce)') : null;
export const reducedMotion = () => !!motionQuery?.matches;
