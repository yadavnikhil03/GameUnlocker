import { appRow, showAppPicker } from './app-list.js';
import { inRootManager, send } from './api.js';
import { ask, attempt, openDialog, toast } from './dialogs.js';
import { $, html, render } from './html.js';
import { appName } from './names.js';
import { startReport } from './report.js';
import { leftAlone, loadConfig, onChange, state, toggleLeftAlone } from './state.js';

const dialog = $('#left-alone-dialog');

function renderLeftAlone() {
  const count = leftAlone().length;
  $('#left-alone-note').textContent = count === 0
    ? 'Game Unlocker never touches the apps you put here'
    : `Game Unlocker never touches these ${count} ${count === 1 ? 'app' : 'apps'}`;
}

function openLeftAlone() {
  render(dialog, html`
    <div class="sheet-body">
      <header class="sheet-head">
        <h2>Apps to leave alone</h2>
        <button type="button" class="button quiet" data-close>Done</button>
      </header>
      <p>Good for banking and payment apps. This wins over anything set on the Games page.</p>
      <ul class="rows" id="left-alone-list"></ul>
      <h3>Add another app</h3>
      <div id="left-alone-picker"></div>
    </div>`);
  const list = $('#left-alone-list');
  const showList = () => render(list, leftAlone().map(pkg => html`
    <li class="row">${appRow(pkg, {
      end: html`<button type="button" class="button quiet" data-remove="${pkg}" aria-label="Remove ${appName(pkg)}">Remove</button>`,
    })}</li>`));

  const toggle = async (pkg, button) => {
    if (!await attempt(button, () => toggleLeftAlone(pkg))) return;
    showList();
    updatePicker();
  };
  const updatePicker = showAppPicker($('#left-alone-picker'), {
    noteFor: pkg => leftAlone().includes(pkg) && 'Already left alone',
    onPick: pkg => {
      if (!leftAlone().includes(pkg)) toggle(pkg);
    },
  });
  list.addEventListener('click', event => {
    const button = event.target.closest('[data-remove]');
    if (button) toggle(button.dataset.remove, button);
  });
  showList();
  openDialog(dialog);
}

async function backUp(button) {
  await attempt(button, async () => {
    if (inRootManager) {
      const { path } = await send('backup_config');
      toast(`Saved to ${path}`);
      return;
    }
    const file = new Blob([JSON.stringify(state.config, null, 2)], { type: 'application/json' });
    const link = document.createElement('a');
    link.href = URL.createObjectURL(file);
    link.download = 'GameUnlocker_config_backup.json';
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href), 1000);
    toast('Saved to your downloads.');
  });
}

async function restore(file) {
  const restored = await attempt(null, async () => {
    let backup;
    try {
      backup = JSON.parse(await file.text());
    } catch {
      throw new Error('That file is not a Game Unlocker backup.');
    }
    if (!backup?.profiles || !Array.isArray(backup.routing_rules)) {
      throw new Error('That file is not a Game Unlocker backup.');
    }
    const confirmed = await ask({
      title: 'Replace your setup?',
      text: `The backup has ${backup.routing_rules.length} games. It replaces everything you have now.`,
      action: 'Replace',
    });
    if (!confirmed) return;
    await send('upload_config', {}, backup);
    await loadConfig();
    toast('Restored. Close your games fully and open them again.');
  });
  return restored;
}

const systemDark = matchMedia('(prefers-color-scheme: dark)');

function applyTheme(choice) {
  const isDark = choice === 'dark' || (choice === 'system' && systemDark.matches);
  document.documentElement.dataset.theme = isDark ? 'dark' : 'light';
}

function startTheme() {
  const form = $('#theme');
  form.elements.theme.value = localStorage.getItem('gu_theme') || 'system';
  form.addEventListener('change', () => {
    const choice = form.elements.theme.value;
    localStorage.setItem('gu_theme', choice);
    applyTheme(choice);
  });
  systemDark.addEventListener('change', () => applyTheme(form.elements.theme.value));
}

export function startSettings() {
  onChange(renderLeftAlone);
  startTheme();
  startReport();
  $('#open-left-alone').addEventListener('click', openLeftAlone);
  $('#back-up').addEventListener('click', event => backUp(event.currentTarget));
  const input = $('#restore-file');
  $('#restore').addEventListener('click', () => input.click());
  input.addEventListener('change', async () => {
    const [file] = input.files;
    if (file) await restore(file);
    input.value = '';
  });
}
