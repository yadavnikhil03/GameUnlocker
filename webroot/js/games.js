import { appIcon, appRow, showAppPicker } from './app-list.js';
import { attempt, openDialog, toast } from './dialogs.js';
import { canShowGpu, realGpu } from './gpu.js';
import { $, html, render } from './html.js';
import { appName, phoneName } from './names.js';
import { phoneDrawing, phoneFinish } from './phone-art.js';
import { showPhoneStage } from './phone-stage.js';
import {
  allGames, findGame, leftAlone, onChange, phones, removeGame, saveGame, state,
} from './state.js';

const dialog = $('#game-dialog');
const search = $('#games-search');

// Android 12 brought the game service that this needs.
const canScale = () => state.device?.sdk >= 31;

function gameNote({ pkg, phone, gpu, cpu, scale }) {
  if (leftAlone().includes(pkg)) return 'Left alone, see Settings';
  const showsGpu = gpu && canShowGpu(phones()[phone]?.GL_RENDERER);
  const chips = [showsGpu && 'graphics', cpu && 'processor'].filter(Boolean).join(' and ');
  return [
    phone ? phoneName(phone) : 'Your own phone',
    chips && `${chips} name`,
    scale !== 'full' && `${scale * 100}% resolution`,
  ].filter(Boolean).join(' + ');
}

function gameTile(game) {
  const content = html`
    ${appIcon(game.pkg)}
    <span class="tile-text"><strong>${appName(game.pkg)}</strong><span>${gameNote(game)}</span></span>
    ${phoneDrawing(game.phone)}`;
  const look = `tile ${phoneFinish(game.phone)}`;
  if (game.isPattern) return html`<li class="${look}">${content}</li>`;
  return html`<li><button type="button" class="${look}" data-game="${game.pkg}">${content}</button></li>`;
}

function gameRow(game) {
  const content = appRow(game.pkg, { note: gameNote(game), end: phoneDrawing(game.phone) });
  if (game.isPattern) return html`<li class="row">${content}</li>`;
  return html`<li><button type="button" class="row" data-game="${game.pkg}">${content}</button></li>`;
}

function renderGames() {
  const query = search.value.trim().toLowerCase();
  const games = allGames()
    .filter(({ pkg, phone }) => `${appName(pkg)} ${pkg} ${phoneName(phone)}`.toLowerCase().includes(query))
    .sort((a, b) => appName(a.pkg).localeCompare(appName(b.pkg)));
  // Until the app list is known, nothing can be called "not installed".
  const isInstalled = ({ pkg, isPattern }) => isPattern || !state.apps || state.apps.has(pkg);
  const here = games.filter(isInstalled);
  const missing = games.filter(game => !isInstalled(game));

  search.hidden = here.length < 8 && !query;
  render($('#games-list'), html`
    ${here.length > 0 && html`<ul class="tiles">${here.map(gameTile)}</ul>`}
    ${here.length === 0 && !query && html`
      <div class="empty">
        <p>None of your installed games are set up yet.</p>
        <button type="button" class="button" data-add-game>Add a game</button>
      </div>`}
    ${games.length === 0 && query && html`<p class="empty">No game matches “${search.value.trim()}”.</p>`}
    ${missing.length > 0 && html`
      <details class="not-installed" ${query && html`open`}>
        <summary>Ready for ${missing.length} more ${missing.length === 1 ? 'game' : 'games'} you haven't installed</summary>
        <ul class="rows">${missing.map(gameRow)}</ul>
      </details>`}`);
}

function renderDevice() {
  if (!state.device) return;
  const { brand, model, android } = state.device;
  const name = model.toLowerCase().startsWith(brand.toLowerCase()) ? model : `${brand} ${model}`;
  $('#device').textContent = `Your phone: ${name}, Android ${android}.`;
}

function openPicker() {
  render(dialog, html`
    <div class="sheet-body">
      <header class="sheet-head">
        <h2>Which game?</h2>
        <button type="button" class="button quiet" data-close>Cancel</button>
      </header>
      <div id="game-picker"></div>
    </div>`);
  showAppPicker($('#game-picker'), {
    noteFor: pkg => {
      const { phone } = findGame(pkg);
      return phone && `Sees ${phoneName(phone)}`;
    },
    onPick: showEditor,
  });
  openDialog(dialog);
}

function openEditor(pkg) {
  showEditor(pkg);
  openDialog(dialog);
}

function chipSwitch(name, title, checked) {
  return html`
    <label class="switch-row">
      <span class="row-text"><strong>${title}</strong><small id="${name}-note"></small></span>
      <input type="checkbox" class="switch" role="switch" name="${name}" ${checked && html`checked`}>
    </label>`;
}

function scaleChoice(chosen) {
  const choices = [['full', 'Full'], ['0.85', '85%'], ['0.7', '70%'], ['0.5', '50%']];
  return html`
    <fieldset class="scale">
      <legend>Resolution</legend>
      <p>Lower is faster and keeps the phone cooler, but the picture gets softer.</p>
      <div class="segments">
        ${choices.map(([value, label]) => html`
          <label><input type="radio" name="scale" value="${value}" ${value === chosen && html`checked`}><span>${label}</span></label>`)}
      </div>
    </fieldset>`;
}

function showEditor(pkg) {
  const game = findGame(pkg);
  const isNew = !game.phone && !game.cpu && game.scale === 'full';
  render(dialog, html`
    <form class="stage">
      <header class="sheet-head">
        ${appRow(pkg)}
        <button type="button" class="button quiet" data-close>Cancel</button>
      </header>
      <div class="stage-phones"></div>
      <div class="stage-panel">
        ${canScale() && scaleChoice(game.scale)}
        <fieldset>
          <legend>Extra changes</legend>
          <p>Most games don't need these. Anti-cheat can notice them, so leave them off unless a setting stays
            locked.</p>
          ${chipSwitch('gpu', 'Graphics name', game.gpu)}
          ${chipSwitch('cpu', 'Processor name', game.cpu)}
        </fieldset>
        <div class="actions">
          ${!isNew && html`<button type="button" class="button danger-text" data-remove>Remove game</button>`}
          <button class="button" data-save>Save</button>
        </div>
      </div>
    </form>`);
  dialog.scrollTop = 0;

  const form = $('form', dialog);
  const update = () => updateEditor(pkg, form);
  showPhoneStage(form, { title: `${appName(pkg)} sees`, chosen: game.phone });
  form.addEventListener('change', update);
  form.addEventListener('submit', event => {
    event.preventDefault();
    save(pkg, form);
  });
  $('[data-remove]', form)?.addEventListener('click', event => remove(pkg, event.currentTarget));
  update();
}

function gpuNote(renderer, fits) {
  if (!renderer) return 'Pick a phone first.';
  if (!fits) return `Not possible: your graphics chip is ${realGpu()}, and games can crash if they are told it is ${renderer}.`;
  return `Shows ${renderer}. Can cause graphics glitches.`;
}

// Without the choice on screen, or with another value in config.json, it stays as it is.
const chosenScale = (pkg, form) => form.elements.scale?.value || findGame(pkg).scale;

function updateEditor(pkg, form) {
  const { phone, gpu, cpu } = form.elements;
  const profile = phones()[phone.value];
  const renderer = profile?.GL_RENDERER;
  const fits = canShowGpu(renderer);
  // A phone without a model only changes the graphics name, so it needs the switch.
  const graphicsOnly = Boolean(renderer) && !profile.MODEL;
  gpu.disabled = !renderer || !fits || graphicsOnly;
  if (gpu.disabled) gpu.checked = graphicsOnly && fits;
  $('#gpu-note').textContent = gpuNote(renderer, fits);
  $('#cpu-note').textContent = `Shows ${profile?.SOC_MODEL || 'Snapdragon 8 Gen 3'}. Your real speed stays the same.`;
  $('[data-save]', form).disabled = (!phone.value || (graphicsOnly && !fits)) && !cpu.checked && chosenScale(pkg, form) === 'full';
}

async function save(pkg, form) {
  const { phone, gpu, cpu } = form.elements;
  const next = { pkg, phone: phone.value, gpu: gpu.checked, cpu: cpu.checked, scale: chosenScale(pkg, form) };
  if (await attempt($('[data-save]', form), () => saveGame(next))) {
    dialog.close();
    toast(`Saved. Close ${appName(pkg)} fully and open it again.`);
  }
}

async function remove(pkg, button) {
  if (await attempt(button, () => removeGame(pkg))) {
    dialog.close();
    toast(`Removed. ${appName(pkg)} will see your own phone.`);
  }
}

export function startGames() {
  onChange(renderGames);
  onChange(renderDevice);
  search.addEventListener('input', renderGames);
  $('#games').addEventListener('click', event => {
    if (event.target.closest('[data-add-game]')) openPicker();
    const row = event.target.closest('[data-game]');
    if (row) openEditor(row.dataset.game);
  });
}
