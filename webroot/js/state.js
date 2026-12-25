import { PKG_RE, send } from './api.js';

export const state = {
  config: null,
  apps: null, // Map of package -> { name, isSystem }, null until the list is read
  device: null,
};

const listeners = [];

export function onChange(listener) {
  listeners.push(listener);
}

function notify() {
  if (state.config) listeners.forEach(listener => listener());
}

export async function loadConfig() {
  state.config = await send('get_config');
  notify();
}

export async function loadApps() {
  const { apps } = await send('get_apps');
  state.apps = new Map(apps.filter(app => PKG_RE.test(app.package)).map(app => [app.package, app]));
  notify();
}

export async function loadDevice() {
  state.device = await send('get_device_info');
  notify();
}

const gpuList = () => state.config.gpu_spoof || [];
const scales = () => state.config.render_scale || {};
const cpuList = () => state.config.cpu_spoof?.with_cpu || [];

export const phones = () => state.config.profiles;
export const leftAlone = () => state.config.cpu_spoof?.blacklist || [];

export function findGame(pkg) {
  const rule = state.config.routing_rules.find(r => r.pattern === pkg);
  return {
    pkg,
    phone: rule?.profile || '',
    gpu: gpuList().includes(pkg),
    cpu: cpuList().includes(pkg),
    scale: String(scales()[pkg] || 'full'),
    // Prefix and wildcard rules can only be written by hand in config.json.
    isPattern: Boolean(rule) && rule.type !== 'exact',
  };
}

// Games with a phone, plus those that only have their chip name or resolution changed.
export function allGames() {
  const packages = new Set([...state.config.routing_rules.map(r => r.pattern), ...cpuList(), ...Object.keys(scales())]);
  return [...packages].map(findGame);
}

export async function saveGame(next) {
  const { pkg } = next;
  const current = findGame(pkg);
  try {
    if (next.phone && next.phone !== current.phone) await send('add_game', { pkg, profile: next.phone });
    if (!next.phone && current.phone) await send('remove_game', { pkg });
    if (next.gpu !== current.gpu) await send('toggle_gpu', { pkg });
    if (next.cpu !== current.cpu) await send('toggle_cpu_list', { pkg, mode: 'with_cpu' });
    if (next.scale !== current.scale) await send('set_scale', { pkg, scale: next.scale });
  } finally {
    await loadConfig();
  }
}

export const removeGame = pkg => saveGame({ pkg, phone: '', gpu: false, cpu: false, scale: 'full' });

export async function toggleLeftAlone(pkg) {
  await send('toggle_cpu_list', { pkg, mode: 'blacklist' });
  await loadConfig();
}
