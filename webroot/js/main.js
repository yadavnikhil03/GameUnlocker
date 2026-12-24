import { startGames } from './games.js';
import { $, html, render } from './html.js';
import { openLog, startLog } from './log.js';
import { startPhones } from './phones.js';
import { startSettings } from './settings.js';
import { loadApps, loadConfig, loadDevice } from './state.js';

// The page follows the address, so Android's back gesture works between tabs.
function showPage() {
  const name = location.hash.slice(1);
  const page = document.getElementById(name)?.matches('.page') ? name : 'games';
  document.querySelectorAll('.page').forEach(section => {
    section.hidden = section.id !== page;
  });
  document.querySelectorAll('.tabs a').forEach(link => {
    const isCurrent = link.hash === `#${page}` || (page === 'log' && link.hash === '#settings');
    link.toggleAttribute('aria-current', isCurrent);
  });
  window.scrollTo(0, 0);
  if (page === 'log') openLog();
}

function showLoadError(error) {
  render($('#games-list'), html`
    <div class="empty">
      <p>${error.message}</p>
      <button type="button" class="button" id="retry">Try again</button>
    </div>`);
  $('#retry').addEventListener('click', load);
}

async function load() {
  // The app list can be slow, so give it a head start but do not wait for it.
  // Without it the page still works, it just cannot tell what is installed.
  const apps = loadApps().catch(error => console.warn('Could not read the app list:', error));
  loadDevice().catch(error => console.warn('Could not read the phone details:', error));
  await Promise.race([apps, new Promise(resolve => setTimeout(resolve, 800))]);
  await loadConfig().catch(showLoadError);
}

startGames();
startPhones();
startSettings();
startLog();
window.addEventListener('hashchange', showPage);
showPage();
load();
