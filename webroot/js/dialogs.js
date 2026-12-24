import { $, html, render } from './html.js';

// Open dialogs, topmost last. Each one adds a history entry so that Android's
// back gesture closes the dialog and not the whole page.
const open = [];
const depth = () => history.state?.depth || 0;

export function openDialog(dialog) {
  dialog.showModal();
  open.push(dialog);
  history.pushState({ depth: open.length }, '');
}

document.addEventListener('close', event => {
  const index = open.indexOf(event.target);
  if (index < 0) return;
  open.splice(index, 1);
  if (depth() > open.length) history.back();
}, true);

window.addEventListener('popstate', () => {
  while (open.length > depth()) open.pop().close();
});

document.addEventListener('click', event => {
  const isBackdrop = event.target.tagName === 'DIALOG';
  const closer = event.target.closest('[data-close]');
  if (isBackdrop) event.target.close();
  else if (closer) closer.closest('dialog').close();
});

// Resolves to true if the user picks the action. window.confirm() is not used
// because some root manager WebViews ignore it.
export function ask({ title, text, action }) {
  const dialog = $('#ask');
  render(dialog, html`
    <form method="dialog" class="sheet-body">
      <h2>${title}</h2>
      <p>${text}</p>
      <div class="actions">
        <button class="button quiet" value="no">Cancel</button>
        <button class="button danger" value="yes">${action}</button>
      </div>
    </form>`);
  dialog.returnValue = '';
  openDialog(dialog);
  return new Promise(resolve => {
    dialog.addEventListener('close', () => resolve(dialog.returnValue === 'yes'), { once: true });
  });
}

const toastBox = $('#toast');
let toastTimer;

export function toast(message, { error = false } = {}) {
  // An open dialog covers the whole page, so the message has to be inside it. One that
  // was just closed stays in the list until its close event.
  const top = open.filter(dialog => dialog.open).pop();
  (top || document.body).append(toastBox);
  toastBox.textContent = message;
  toastBox.className = error ? 'visible error' : 'visible';
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => {
    toastBox.className = '';
  }, error ? 6000 : 3500);
}

// Runs a change while its button is disabled. Returns false if it failed.
export async function attempt(button, change) {
  if (button) button.disabled = true;
  try {
    await change();
    return true;
  } catch (error) {
    toast(error.message, { error: true });
    return false;
  } finally {
    if (button) button.disabled = false;
  }
}
