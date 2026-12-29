// Opens the bug report form on GitHub with the log already filled in, because most people
// don't know where to find a saved file.
import { openPage, send } from './api.js';
import { attempt } from './dialogs.js';
import { $ } from './html.js';

const FORM = 'https://github.com/yadavnikhil03/GameUnlocker/issues/new?template=bug_report.yml&log=';

// GitHub answers with an error from about 5300 characters on when the person has to sign in first.
const MAX_LINK = 4700;
const CRASH_ROOM = 1800;

const encode = text => encodeURIComponent(text).replace(/'/g, '%27');

// The newest lines are the last ones, so those are kept.
function newest(lines, room) {
  const kept = [];
  for (const line of lines.map(text => [...text].slice(0, 300).join('')).reverse()) {
    room -= encode(`${line}\n`).length;
    if (room < 0) break;
    kept.unshift(line);
  }
  return kept.join('\n');
}

export function reportLink(report, path) {
  const parts = {};
  for (const part of report.split(/^(?==== )/m)) {
    const [title, ...lines] = part.trimEnd().split('\n');
    parts[title.replace(/=/g, '').trim()] = lines;
  }
  const intro = [
    ...(parts.Phone || []), '',
    ...(parts.Games || []).slice(0, 12), '',
    `Shortened. Full log on the phone: ${path}`, '',
    'Crashes:', '',
  ].join('\n');
  const crashes = newest(parts['Game crashes'] || [], CRASH_ROOM) || 'none found';
  const start = `${FORM}${encode(`${intro}${crashes}\n\nModule:\n`)}`;
  return start + encode(newest(parts['Module log'] || [], MAX_LINK - start.length));
}

export function startReport() {
  $('#report').addEventListener('click', event => attempt(event.currentTarget, async () => {
    const { path, report } = await send('save_logs');
    await openPage(reportLink(report, path));
  }));
}
