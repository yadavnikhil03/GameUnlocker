import { PROFILE_RE, send } from './api.js';
import { ask, attempt, openDialog, toast } from './dialogs.js';
import { $, html, render } from './html.js';
import { appName, phoneKey, phoneName } from './names.js';
import { phoneDrawing, phoneFinish } from './phone-art.js';
import { loadConfig, onChange, phones, state } from './state.js';

const dialog = $('#phone-dialog');

const SHARED_PHONES_URL = 'https://raw.githubusercontent.com/yadavnikhil03/GameUnlocker/main/cloud_profiles.json';
const DOWNLOAD_LIMIT_MS = 10000;

const FIELDS = [
  { key: 'MANUFACTURER', label: 'Made by', example: 'Samsung', required: true },
  { key: 'BRAND', label: 'Brand', example: 'samsung' },
  { key: 'MODEL', label: 'Model number', example: 'SM-S928B', required: true },
  { key: 'DEVICE', label: 'Device code', example: 'e3q' },
  { key: 'PRODUCT', label: 'Product code', example: 'e3qxxx' },
  { key: 'BOARD', label: 'Board', example: 'pineapple' },
  { key: 'SOC_MODEL', label: 'Chip', example: 'SM8650' },
  { key: 'SOC_MANUFACTURER', label: 'Chip made by', example: 'Qualcomm' },
  { key: 'GL_VENDOR', label: 'Graphics made by', example: 'Qualcomm' },
  { key: 'GL_RENDERER', label: 'Graphics', example: 'Adreno (TM) 750' },
  { key: 'ANDROID_VERSION', label: 'Android version', example: '16' },
  { key: 'SECURITY_PATCH', label: 'Security update', example: '2026-04-05' },
  { key: 'FINGERPRINT', label: 'Build fingerprint', example: 'samsung/e3qxxx/e3q:16/…', required: true, wide: true },
];

const gamesUsing = key => state.config.routing_rules.filter(rule => rule.profile === key).map(rule => rule.pattern);

function usage(key) {
  const count = gamesUsing(key).length;
  return count === 0 ? 'Not used yet' : `${count} ${count === 1 ? 'game' : 'games'}`;
}

function renderPhones() {
  render($('#phones-list'), html`
    ${Object.keys(phones()).map(key => html`
      <li><button type="button" class="phone-tile ${phoneFinish(key)}" data-phone="${key}">
        <strong>${phoneName(key)}</strong>
        <span>${usage(key)}</span>
        ${phoneDrawing(key)}
      </button></li>`)}`);
}

function openPhone(key) {
  const profile = phones()[key];
  const games = [...new Set(gamesUsing(key).map(appName))];
  const shown = games.slice(0, 6).join(', ') + (games.length > 6 ? ` and ${games.length - 6} more` : '');
  render(dialog, html`
    <div class="sheet-body">
      <header class="sheet-head">
        <h2>${phoneName(key)}</h2>
        <button type="button" class="button quiet" data-close>Close</button>
      </header>
      <div class="phone-poster ${phoneFinish(key)}">${phoneDrawing(key)}</div>
      <dl class="details">
        ${FIELDS.filter(field => profile[field.key] && !field.wide).map(field => html`
          <div><dt>${field.label}</dt><dd>${profile[field.key]}</dd></div>`)}
      </dl>
      <p>${games.length > 0 ? `Used by ${shown}.` : 'No game uses this phone yet.'}</p>
      <div class="actions">
        <button type="button" class="button quiet danger-text" data-delete>Delete</button>
        ${profile.MODEL && html`
          <button type="button" class="button quiet" data-copy>Make a copy</button>
          <button type="button" class="button" data-edit>Edit</button>`}
      </div>
    </div>`);
  $('[data-delete]', dialog).addEventListener('click', () => deletePhone(key));
  $('[data-copy]', dialog)?.addEventListener('click', () => showForm({ profile }));
  $('[data-edit]', dialog)?.addEventListener('click', () => showForm({ key, profile }));
  openDialog(dialog);
}

async function deletePhone(key) {
  const count = gamesUsing(key).length;
  const confirmed = await ask({
    title: `Delete ${phoneName(key)}?`,
    text: count > 0
      ? `${count} ${count === 1 ? 'game goes' : 'games go'} back to seeing your own phone.`
      : 'No game uses it.',
    action: 'Delete phone',
  });
  if (!confirmed) return;
  const deleted = await attempt(null, async () => {
    await send('delete_profile', { profile: key });
    await loadConfig();
  });
  if (deleted) {
    dialog.close();
    toast(`${phoneName(key)} deleted.`);
  }
}

// Without a key the form creates a new phone, prefilled from profile if given.
function showForm({ key = '', profile = {} }) {
  render(dialog, html`
    <form class="sheet-body">
      <header class="sheet-head">
        <h2>${key ? `Edit ${phoneName(key)}` : 'New phone'}</h2>
        <button type="button" class="button quiet" data-close>Cancel</button>
      </header>
      ${!key && html`
        <label class="field"><span>Name</span>
          <input name="name" required maxlength="40" placeholder="OnePlus 12" autocomplete="off"></label>`}
      <p>Copy these from the real phone's build.prop. You can leave out what you don't know, except the model
        number, maker and fingerprint.</p>
      <div class="fields">
        ${FIELDS.map(({ key: name, label, example, required, wide }) => html`
          <label class="field ${wide && 'wide'}"><span>${label}</span>
            <input name="${name}" value="${profile[name]}" placeholder="${example}" ${required && html`required`}
              autocomplete="off" autocapitalize="none" spellcheck="false"></label>`)}
      </div>
      <div class="actions"><button class="button" data-save>Save phone</button></div>
    </form>`);
  dialog.scrollTop = 0;
  const form = $('form', dialog);
  form.addEventListener('submit', event => {
    event.preventDefault();
    savePhone(key || phoneKey(form.elements.name.value), !key, profile, new FormData(form));
  });
}

async function savePhone(key, isNew, source, form) {
  if (!PROFILE_RE.test(key)) {
    toast('Start the name with a letter from A to Z.', { error: true });
    return;
  }
  if (isNew && phones()[key]) {
    toast(`You already have ${phoneName(key)}. Pick another name.`, { error: true });
    return;
  }

  const profile = { ...source };
  for (const field of FIELDS) {
    const value = form.get(field.key).trim();
    if (value) profile[field.key] = value;
    else delete profile[field.key];
  }
  // These have no field in the form and are wrong for a different phone.
  if (profile.SOC_MODEL !== source.SOC_MODEL) {
    delete profile.SOC_ID;
    delete profile.HARDWARE;
  }
  if (profile.BRAND !== source.BRAND) delete profile.BRAND_FOR_DEVICE;

  const saved = await attempt($('[data-save]', dialog), async () => {
    await send('add_profile', {}, { name: key, ...profile });
    await loadConfig();
  });
  if (saved) {
    dialog.close();
    toast(`${phoneName(key)} saved.`);
  }
}

async function fetchSharedPhones() {
  const limit = new AbortController();
  const timer = setTimeout(() => limit.abort(), DOWNLOAD_LIMIT_MS);
  let response;
  let list;
  try {
    response = await fetch(SHARED_PHONES_URL, { cache: 'no-cache', signal: limit.signal });
    if (response.ok) list = await response.json();
  } catch {
    throw new Error('Could not reach GitHub. Check your internet connection and try again.');
  } finally {
    clearTimeout(timer);
  }
  if (!list?.profiles) throw new Error('The list of phones is not available right now. Try again later.');
  return list.profiles;
}

// Only phones are taken from the shared list, never its game rules.
async function checkForPhones(button) {
  const label = button.textContent;
  button.textContent = 'Checking…';
  await attempt(button, async () => {
    const shared = await fetchSharedPhones();
    const mine = phones();
    const added = Object.keys(shared).filter(key => !mine[key]);
    const changed = Object.keys(shared)
      .filter(key => mine[key] && Object.entries(shared[key]).some(([name, value]) => mine[key][name] !== value));

    const replace = changed.length > 0 && await ask({
      title: 'Update phone details?',
      text: `The shared list has other details for ${changed.map(phoneName).join(', ')}. This replaces yours.`,
      action: 'Update',
    });
    const wanted = replace ? [...added, ...changed] : added;
    if (wanted.length === 0) {
      toast(changed.length > 0 ? 'Nothing was changed.' : 'Your phones are up to date.');
      return;
    }
    const profiles = { ...mine };
    for (const key of wanted) profiles[key] = { ...mine[key], ...shared[key] };
    await send('upload_config', {}, { ...state.config, profiles });
    await loadConfig();
    toast(`${wanted.map(phoneName).join(', ')} ${replace ? 'updated' : 'added'}.`);
  });
  button.textContent = label;
}

export function startPhones() {
  onChange(renderPhones);
  $('#phones-list').addEventListener('click', event => {
    const tile = event.target.closest('[data-phone]');
    if (tile) openPhone(tile.dataset.phone);
  });
  $('#new-phone').addEventListener('click', () => {
    showForm({});
    openDialog(dialog);
  });
  $('#update-phones').addEventListener('click', event => checkForPhones(event.currentTarget));
}
