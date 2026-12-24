import { inRootManager, PKG_RE } from './api.js';
import { $, html, render } from './html.js';
import { appName, isLikelyGame } from './names.js';
import { state } from './state.js';

export function appIcon(pkg) {
  const letter = appName(pkg).charAt(0).toUpperCase();
  return html`
    <span class="app-icon" aria-hidden="true">
      ${inRootManager ? html`<img src="ksu://icon/${pkg}" alt="" data-letter="${letter}">` : letter}
    </span>`;
}

// Icons the manager cannot provide fall back to the first letter.
document.addEventListener('error', event => {
  const { letter } = event.target.dataset || {};
  if (letter) event.target.replaceWith(letter);
}, true);

export function appRow(pkg, { note = pkg, end = '' } = {}) {
  return html`
    ${appIcon(pkg)}
    <span class="row-text"><strong>${appName(pkg)}</strong><small>${note}</small></span>
    ${end}`;
}

function matches(pkg, query) {
  return pkg.toLowerCase().includes(query) || appName(pkg).toLowerCase().includes(query);
}

function results(query, noteFor) {
  const typed = query.trim();
  const found = [...(state.apps?.keys() || [])]
    .filter(pkg => matches(pkg, typed.toLowerCase()))
    .sort((a, b) => appName(a).localeCompare(appName(b)));
  const option = pkg => html`
    <li><button type="button" class="row" data-pick="${pkg}">${appRow(pkg, { note: noteFor(pkg) || pkg })}</button></li>`;
  const group = (title, packages) => packages.length > 0 && html`
    <h3>${title}</h3>
    <ul class="rows">${packages.map(option)}</ul>`;

  if (found.length > 0) {
    return [
      group('Games', found.filter(isLikelyGame)),
      group('Other apps', found.filter(pkg => !isLikelyGame(pkg))),
    ];
  }
  if (PKG_RE.test(typed)) return group('Not installed', [typed]);
  if (!state.apps) return html`<p class="empty">Reading your apps…</p>`;
  return html`<p class="empty">No app matches. You can also type a full package name, like com.example.game.</p>`;
}

// A searchable list of installed apps. noteFor(pkg) replaces the package name
// under an app, onPick(pkg) runs when one is tapped.
export function showAppPicker(container, { noteFor = () => '', onPick }) {
  render(container, html`
    <input class="search" type="search" placeholder="Search your apps" aria-label="Search your apps"
      autocomplete="off" autocapitalize="none" spellcheck="false">
    <div class="picker-results"></div>`);
  const input = $('input', container);
  const list = $('.picker-results', container);
  const update = () => render(list, results(input.value, noteFor));
  input.addEventListener('input', update);
  list.addEventListener('click', event => {
    const button = event.target.closest('[data-pick]');
    if (button) onPick(button.dataset.pick);
  });
  update();
  return update;
}
