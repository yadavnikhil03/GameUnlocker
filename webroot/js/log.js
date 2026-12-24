import { send } from './api.js';
import { attempt, toast } from './dialogs.js';
import { $, html, render } from './html.js';

const PROBLEM = /\bE\/GameUnlocker|error|failed|denied/i;

const EMPTY = {
  session: 'Nothing here yet. Open a game, then refresh.',
  logcat: 'Nothing here yet. Open a game, then refresh.',
  crashes: 'No recent game crashes found.',
  prev: 'Nothing was saved before the last restart.',
};

const controls = $('#log-controls');
let logs = null;

const currentText = () => logs?.[controls.elements.source.value] || '';

function renderLog() {
  const query = controls.elements.filter.value.trim().toLowerCase();
  const lines = currentText().split('\n').filter(line => line.trim() && line.toLowerCase().includes(query));
  const box = $('#log-lines');
  render(box, lines.length > 0
    ? lines.map(line => html`<div class="${PROBLEM.test(line) && 'problem'}">${line}</div>`)
    : html`<p class="empty">${query ? 'No line matches.' : EMPTY[controls.elements.source.value]}</p>`);
  box.scrollTop = box.scrollHeight;
}

async function loadLog(button) {
  await attempt(button, async () => {
    logs = await send('generate_logs');
    $('#service-status').textContent = logs.daemon_pid
      ? 'Performance mode is ready and turns on while you play.'
      : 'Performance mode is not running. Restart your phone to start it.';
    renderLog();
  });
}

async function copyLog() {
  const text = currentText();
  try {
    await navigator.clipboard.writeText(text);
  } catch {
    // The clipboard API is missing in some root manager WebViews.
    const area = document.createElement('textarea');
    area.value = text;
    document.body.append(area);
    area.select();
    document.execCommand('copy');
    area.remove();
  }
  toast('Log copied.');
}

const ACTIONS = {
  refresh: loadLog,
  copy: copyLog,
  save: button => attempt(button, async () => {
    const { path } = await send('save_logs');
    toast(`Saved to ${path}`);
  }),
  clear: button => attempt(button, async () => {
    await send('clear_logs');
    logs = await send('generate_logs');
    renderLog();
    toast('Log cleared.');
  }),
};

export function startLog() {
  controls.addEventListener('input', renderLog);
  controls.addEventListener('submit', event => event.preventDefault());
  $('#log').addEventListener('click', event => {
    const button = event.target.closest('[data-log]');
    if (button) ACTIONS[button.dataset.log](button);
  });
}

export function openLog() {
  if (!logs) loadLog();
}
