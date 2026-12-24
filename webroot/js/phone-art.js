import { html } from './html.js';

// The back of each phone, drawn on a 60 x 116 canvas. Lens positions follow the
// real camera layout, so a phone can be recognised without its logo.
const DRAWINGS = [
  {
    match: /S25_ULTRA/,
    finish: 'ice',
    corner: 9,
    lenses: [[15, 17, 6.5], [15, 34, 6.5], [15, 51, 6.5], [30, 22, 3.5], [30, 39, 4.5]],
    flash: [30, 30],
  },
  {
    match: /S2\d_ULTRA/,
    finish: 'titanium',
    corner: 3,
    lenses: [[14, 16, 6], [14, 32, 6], [14, 48, 6], [28, 21, 3.5], [28, 37, 4.5]],
    flash: [28, 29],
  },
  {
    match: /PIXEL/,
    finish: 'rose',
    corner: 13,
    island: { x: 7, y: 18, width: 46, height: 17, rx: 8.5 },
    lenses: [[16.5, 26.5, 5], [28.5, 26.5, 5], [39, 26.5, 3]],
    flash: [46.5, 26.5],
  },
  {
    match: /REDMAGIC|NUBIA/,
    finish: 'red',
    corner: 4,
    lenses: [[30, 14, 5], [30, 28, 5], [30, 40, 3]],
    flash: [40, 21],
    stripe: true,
  },
  {
    match: /XIAOMI|REDMI|POCO/,
    finish: 'blue',
    corner: 10,
    island: { x: 6, y: 7, width: 24, height: 38, rx: 7 },
    lenses: [[18, 18, 7], [18, 35, 5]],
    flash: [26, 28],
  },
];

const PLAIN = {
  corner: 11,
  island: { x: 7, y: 8, width: 22, height: 22, rx: 7 },
  lenses: [[18, 19, 6]],
  flash: [35, 19],
};
const OWN_PHONE = { ...PLAIN, finish: 'own' };
const OTHER_PHONE = { ...PLAIN, finish: 'yellow' };

function drawingFor(key) {
  if (!key) return OWN_PHONE;
  return DRAWINGS.find(drawing => drawing.match.test(key)) || OTHER_PHONE;
}

// The class that sets a phone's colours, also used to paint what is around it.
export const phoneFinish = key => `finish-${drawingFor(key).finish}`;

function lens([x, y, r]) {
  return html`
    <circle class="lens-ring" cx="${x}" cy="${y}" r="${r}"/>
    <circle class="lens-glass" cx="${x}" cy="${y}" r="${r * 0.62}"/>
    <circle class="lens-glint" cx="${x - r * 0.22}" cy="${y - r * 0.22}" r="${r * 0.17}"/>`;
}

export function phoneDrawing(key) {
  const { corner, island, lenses, flash, stripe } = drawingFor(key);
  return html`
    <svg class="phone ${phoneFinish(key)}" viewBox="0 0 60 116" aria-hidden="true">
      <path class="phone-keys" d="M59.6 30v14M59.6 50v8"/>
      <rect class="phone-body" x="0.75" y="0.75" width="58.5" height="114.5" rx="${corner}"/>
      ${stripe && html`<path class="phone-stripe" d="M30 56v44"/>`}
      ${island && html`<rect class="phone-island" x="${island.x}" y="${island.y}"
        width="${island.width}" height="${island.height}" rx="${island.rx}"/>`}
      ${lenses.map(lens)}
      <circle class="phone-flash" cx="${flash[0]}" cy="${flash[1]}" r="1.6"/>
    </svg>`;
}
