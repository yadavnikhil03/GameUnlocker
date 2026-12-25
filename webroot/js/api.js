// Talks to the module. Root manager WebViews run the commands through ksu.exec,
// a normal browser goes through cgi-bin/api.sh. Both must accept the same actions.

const MODDIR = '/data/adb/modules/Game-Unlocker';
const CONFIG_FILE = MODDIR + '/config.json';
const JQ = MODDIR + '/jq';

export const inRootManager = typeof window.ksu?.exec === 'function';

export const PKG_RE = /^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z0-9_]+)+$/;
export const PROFILE_RE = /^[A-Z][A-Z0-9_]*$/;
const PROFILE_SCHEMA_FILTER = `
  type == "object"
  and length > 0
  and all(.[]; type == "string")
  and any([
    .MANUFACTURER, .BRAND, .BRAND_FOR_DEVICE, .MODEL, .DEVICE, .PRODUCT,
    .FINGERPRINT, .BOARD, .HARDWARE, .GL_VENDOR, .GL_RENDERER, .SOC_MODEL,
    .SOC_MANUFACTURER, .SOC_ID, .ANDROID_VERSION, .SECURITY_PATCH
  ][]; type == "string" and length > 0)
`;
const CONFIG_SCHEMA_FILTER = `
  def valid_package:
    type == "string" and test("^[a-zA-Z][a-zA-Z0-9_]*([.][a-zA-Z0-9_]+)+$");
  def valid_profile:
    type == "object"
    and length > 0
    and all(.[]; type == "string")
    and any([
      .MANUFACTURER, .BRAND, .BRAND_FOR_DEVICE, .MODEL, .DEVICE, .PRODUCT,
      .FINGERPRINT, .BOARD, .HARDWARE, .GL_VENDOR, .GL_RENDERER, .SOC_MODEL,
      .SOC_MANUFACTURER, .SOC_ID, .ANDROID_VERSION, .SECURITY_PATCH
    ][]; type == "string" and length > 0);
  def valid_pattern:
    type == "string" and length > 0 and test("^[a-zA-Z0-9_.*?]+$");
  def valid_rule:
    type == "object"
    and (.type == "exact" or .type == "prefix" or .type == "suffix" or .type == "wildcard")
    and (if .type == "exact" then (.pattern | valid_package) else (.pattern | valid_pattern) end)
    and (.profile | type == "string" and test("^[A-Z][A-Z0-9_]*$"))
    and (.priority | type == "number" and floor == . and . >= -2147483648 and . <= 2147483647);
  . as $config
  | ($config.profiles | type == "object")
  and ($config.routing_rules | type == "array")
  and all($config.profiles | to_entries[];
    (.key | test("^[A-Z][A-Z0-9_]*$")) and (.value | valid_profile))
  and all($config.routing_rules[];
    . as $rule | ($rule | valid_rule) and ($config.profiles | has($rule.profile)))
  and (
    $config.cpu_spoof == null
    or ($config.cpu_spoof | type == "object"
      and ((.blacklist // []) | type == "array" and all(.[]; valid_package))
      and ((.with_cpu // []) | type == "array" and all(.[]; valid_package)))
  )
  and (($config.gpu_spoof // []) | type == "array" and all(.[]; valid_package))
  and (($config.render_scale // {}) | type == "object"
    and all(to_entries[]; (.key | valid_package) and (.value | IN(0.5, 0.7, 0.85))))
`;

function toBase64Utf8(str) {
  const bytes = new TextEncoder().encode(str);
  let bin = '';
  for (let i = 0; i < bytes.length; i++) {
    bin += String.fromCharCode(bytes[i]);
  }
  return btoa(bin);
}

let ksuCbSeq = 0;

// Some managers take a callback name, others return a promise.
function ksuExec(cmd) {
  return new Promise((resolve, reject) => {
    try {
      if (ksu.exec.length === 1) {
        Promise.resolve(ksu.exec(cmd)).then(res => {
          if (typeof res === 'string') return resolve(res.trim());
          if (res && typeof res === 'object') {
            if (res.errno !== 0) {
              return reject(new Error(res.stderr || ('Command failed (exit ' + res.errno + ')')));
            }
            return resolve((res.stdout || '').trim());
          }
          reject(new Error('Unexpected ksu.exec result: ' + String(res)));
        }).catch(reject);
        return;
      }

      const cbName = '__gu_ksu_cb_' + (++ksuCbSeq) + '_' + Date.now();
      const timer = setTimeout(() => {
        delete window[cbName];
        reject(new Error('Command timed out'));
      }, 20000);

      window[cbName] = (errno, stdout, stderr) => {
        clearTimeout(timer);
        delete window[cbName];
        if (Number(errno) !== 0) {
          reject(new Error(stderr || ('Command failed (exit ' + errno + ')')));
        } else {
          resolve(String(stdout || '').trim());
        }
      };

      ksu.exec(cmd, '{}', cbName);
    } catch (e) {
      reject(e);
    }
  });
}

async function ksuJqUpdate(jqCmd, failMsg) {
  const out = await ksuExec(`
    TMP=$(mktemp "${CONFIG_FILE}.XXXXXX") || { echo '{"success": false, "error": "${failMsg}"}'; exit 0; }
    if ${jqCmd} > "$TMP" && [ -s "$TMP" ] && chmod 0644 "$TMP" && mv -f "$TMP" "${CONFIG_FILE}"; then
      echo '{"success": true}'
    else
      rm -f "$TMP"
      echo '{"success": false, "error": "${failMsg}"}'
    fi
  `);
  return JSON.parse(out);
}

async function fetchInstalledViaKsuBridge() {
  if (!window.ksu) return null;
  try {
    let listPackages;
    if (typeof ksu.listAllPackages === 'function') {
      listPackages = () => ksu.listAllPackages();
    } else if (typeof ksu.listPackages === 'function' && ksu.listPackages.length <= 1) {
      listPackages = () => ksu.listPackages('all');
    } else {
      return null;
    }
    const raw = await Promise.race([
      Promise.resolve(listPackages()),
      new Promise((_, rej) => setTimeout(() => rej(new Error('timeout')), 3000))
    ]);
    const pkgs = typeof raw === 'string' ? JSON.parse(raw) : raw;
    if (!Array.isArray(pkgs) || pkgs.length === 0) return null;
    const infoMap = {};
    if (typeof ksu.getPackagesInfo === 'function' && ksu.getPackagesInfo.length <= 1) {
      try {
        const infoRaw = await Promise.race([
          Promise.resolve(ksu.getPackagesInfo(JSON.stringify(pkgs))),
          new Promise((_, rej) => setTimeout(() => rej(new Error('timeout')), 4000))
        ]);
        const infos = typeof infoRaw === 'string' ? JSON.parse(infoRaw) : infoRaw;
        if (Array.isArray(infos)) {
          for (const item of infos) {
            if (item && item.packageName) infoMap[item.packageName] = item;
          }
        }
      } catch (_) {}
    }
    const installedPkgs = [...new Set(pkgs.filter(pkg => typeof pkg === 'string' && PKG_RE.test(pkg)))].sort();
    return {
      success: true,
      apps: installedPkgs.map(pkg => ({
        package: pkg,
        name: infoMap[pkg]?.appLabel || pkg,
        isSystem: infoMap[pkg]?.isSystem === true
      }))
    };
  } catch (_) {
    return null;
  }
}

const commands = {
  async get_config() {
    const out = await ksuExec(`cat "${CONFIG_FILE}"`);
    return JSON.parse(out);
  },

  async get_device_info() {
    const out = await ksuExec(`
      MODEL=$(getprop ro.product.model)
      BRAND=$(getprop ro.product.brand)
      ANDROID=$(getprop ro.build.version.release)
      SDK=$(getprop ro.build.version.sdk)
      SOC=$(getprop ro.soc.model)
      [ -z "$SOC" ] && SOC=$(getprop ro.board.platform)
      GPU=$(dumpsys SurfaceFlinger 2>/dev/null | sed -n 's/^ *GLES: *//p' | head -1)
      ACTIVE_GAMES=$(${JQ} -r '[.routing_rules[].pattern] | length' "${CONFIG_FILE}" 2>/dev/null || echo "0")
      ${JQ} -n --arg model "$MODEL" --arg brand "$BRAND" --arg android "$ANDROID" --argjson sdk "\${SDK:-0}" --arg soc "$SOC" --arg gpu "$GPU" --argjson active_games "\${ACTIVE_GAMES:-0}" '{success:true,model:$model,brand:$brand,android:$android,sdk:$sdk,soc:$soc,gpu:$gpu,active_games:$active_games}'
    `);
    return JSON.parse(out);
  },

  async add_game(params) {
    const pkg = String(params.pkg || '').trim();
    const prof = String(params.profile || '').trim();
    if (!PKG_RE.test(pkg)) return { success: false, error: 'invalid package name' };
    if (!PROFILE_RE.test(prof)) return { success: false, error: 'invalid profile name' };
    const status = await ksuExec(`
      HAS_PROF=$(${JQ} -r --arg p '${prof}' '.profiles | has($p)' "${CONFIG_FILE}" 2>/dev/null)
      if [ "$HAS_PROF" != "true" ]; then echo "NO_PROFILE"; exit 0; fi
      echo "OK"
    `);
    if (status === 'NO_PROFILE') return { success: false, error: 'profile not found' };
    return await ksuJqUpdate(
      `${JQ} --arg pkg '${pkg}' --arg prof '${prof}' '.routing_rules = [.routing_rules[] | select(.pattern != $pkg)] + [{"type": "exact", "pattern": $pkg, "profile": $prof, "priority": 50}]' "${CONFIG_FILE}"`,
      'failed to update config'
    );
  },

  async remove_game(params) {
    const pkg = String(params.pkg || '').trim();
    if (!PKG_RE.test(pkg)) return { success: false, error: 'invalid package name' };
    return await ksuJqUpdate(
      `${JQ} --arg pkg '${pkg}' '.routing_rules = [.routing_rules[] | select(.pattern != $pkg)]' "${CONFIG_FILE}"`,
      'failed to update config'
    );
  },

  async toggle_cpu_list(params) {
    const pkg = String(params.pkg || '').trim();
    const mode = String(params.mode || '').trim();
    if (!PKG_RE.test(pkg)) return { success: false, error: 'invalid package name' };
    if (mode !== 'with_cpu' && mode !== 'blacklist') return { success: false, error: 'invalid mode' };
    return await ksuJqUpdate(
      `${JQ} --arg pkg '${pkg}' --arg mode '${mode}' '.cpu_spoof = (.cpu_spoof // {"blacklist": [], "with_cpu": []}) | .cpu_spoof[$mode] = (if ((.cpu_spoof[$mode] // []) | index($pkg)) != null then [(.cpu_spoof[$mode] // [])[] | select(. != $pkg)] else ((.cpu_spoof[$mode] // []) + [$pkg]) end)' "${CONFIG_FILE}"`,
      'failed to update cpu_spoof'
    );
  },

  async toggle_gpu(params) {
    const pkg = String(params.pkg || '').trim();
    if (!PKG_RE.test(pkg)) return { success: false, error: 'invalid package name' };
    return await ksuJqUpdate(
      `${JQ} --arg pkg '${pkg}' '.gpu_spoof = (if ((.gpu_spoof // []) | index($pkg)) != null then .gpu_spoof - [$pkg] else (.gpu_spoof // []) + [$pkg] end)' "${CONFIG_FILE}"`,
      'failed to update gpu_spoof'
    );
  },

  async set_scale(params) {
    const pkg = String(params.pkg || '').trim();
    const scale = String(params.scale || '');
    if (!PKG_RE.test(pkg)) return { success: false, error: 'invalid package name' };
    if (!['full', '0.5', '0.7', '0.85'].includes(scale)) return { success: false, error: 'invalid scale' };
    const status = await ksuExec(`sh ${MODDIR}/game-scale.sh '${pkg}' '${scale}' >/dev/null 2>&1 && echo OK || echo REFUSED`);
    if (status !== 'OK') {
      return { success: false, error: 'Android does not allow another resolution for this game.' };
    }
    return await ksuJqUpdate(
      `${JQ} --arg pkg '${pkg}' --arg scale '${scale}' '.render_scale = ((.render_scale // {}) | if $scale == "full" then del(.[$pkg]) else .[$pkg] = ($scale | tonumber) end)' "${CONFIG_FILE}"`,
      'failed to save the resolution'
    );
  },

  async add_profile(_params, postBody) {
    if (!postBody) return { success: false, error: 'no data' };
    const body = typeof postBody === 'string' ? postBody : JSON.stringify(postBody);
    const b64 = toBase64Utf8(body);
    const out = await ksuExec(`
      BODY=$(printf '%s' '${b64}' | base64 -d)
      PROFILE_NAME=$(printf '%s' "$BODY" | ${JQ} -r '.name // empty')
      if [ -z "$PROFILE_NAME" ]; then echo '{"success": false, "error": "missing profile name"}'; exit 0; fi
      if ! printf '%s' "$PROFILE_NAME" | grep -Eq '^[A-Z][A-Z0-9_]*$'; then
        echo '{"success": false, "error": "invalid profile name"}'; exit 0
      fi
      if ! printf '%s' "$BODY" | ${JQ} -e 'type == "object" and (.name | type == "string") and (del(.name) | ${PROFILE_SCHEMA_FILTER})' >/dev/null 2>&1; then
        echo '{"success": false, "error": "invalid profile data"}'; exit 0
      fi
      PROFILE_DATA=$(printf '%s' "$BODY" | ${JQ} -c 'del(.name)')
      TMP=$(mktemp "${CONFIG_FILE}.XXXXXX") || { echo '{"success": false, "error": "failed to save profile"}'; exit 0; }
      if ${JQ} --arg name "$PROFILE_NAME" --argjson data "$PROFILE_DATA" '.profiles[$name] = $data' "${CONFIG_FILE}" > "$TMP" && [ -s "$TMP" ] && chmod 0644 "$TMP" && mv -f "$TMP" "${CONFIG_FILE}"; then
        echo '{"success": true}'
      else
        rm -f "$TMP"
        echo '{"success": false, "error": "failed to save profile"}'
      fi
    `);
    return JSON.parse(out);
  },

  async delete_profile(params) {
    const prof = String(params.profile || '').trim();
    if (!PROFILE_RE.test(prof)) return { success: false, error: 'invalid profile name' };
    return await ksuJqUpdate(
      `${JQ} --arg prof '${prof}' 'del(.profiles[$prof]) | .routing_rules = [.routing_rules[] | select(.profile != $prof)]' "${CONFIG_FILE}"`,
      'failed to delete profile'
    );
  },

  async get_apps() {
    const bridged = await fetchInstalledViaKsuBridge();
    if (bridged && Array.isArray(bridged.apps) && bridged.apps.length > 0) {
      return bridged;
    }
    const out = await ksuExec(`
      RAW=$(cmd package list packages 2>/dev/null)
      [ -n "$RAW" ] || RAW=$(pm list packages 2>/dev/null)
      printf '%s\\n' "$RAW" | tr -d '\\r' | sed -n 's/^package://p' | sort -u
    `);
    const pkgs = out.split('\n').map(s => s.trim()).filter(Boolean);
    return {
      success: true,
      apps: pkgs.map(pkg => ({ package: pkg, name: pkg }))
    };
  },

  async upload_config(_params, postBody) {
    if (!postBody) return { success: false, error: 'no data' };
    const body = typeof postBody === 'string' ? postBody : JSON.stringify(postBody);
    const b64 = toBase64Utf8(body);
    const out = await ksuExec(`
      TMP=$(mktemp "${CONFIG_FILE}.XXXXXX") || { echo '{"success": false, "error": "Failed to create temporary config"}'; exit 0; }
      if printf '%s' '${b64}' | base64 -d > "$TMP" &&
         ${JQ} -e '${CONFIG_SCHEMA_FILTER}' "$TMP" >/dev/null 2>&1; then
        if chmod 0644 "$TMP" && mv -f "$TMP" "${CONFIG_FILE}"; then
          sh ${MODDIR}/game-scale.sh </dev/null >/dev/null 2>&1 &
          echo '{"success": true}'
        else
          rm -f "$TMP"
          echo '{"success": false, "error": "Failed to replace config.json"}'
        fi
      else
        rm -f "$TMP"
        echo '{"success": false, "error": "Invalid config JSON schema"}'
      fi
    `);
    return JSON.parse(out);
  },

  async generate_logs() {
    const out = await ksuExec(`
      SESSION_TXT=""
      PREV_TXT=""
      [ -f /data/adb/gameunlocker/logs/session.log ] && SESSION_TXT=$(tail -n 300 /data/adb/gameunlocker/logs/session.log 2>/dev/null)
      [ -f /data/adb/gameunlocker/logs/session.prev.log ] && PREV_TXT=$(tail -n 150 /data/adb/gameunlocker/logs/session.prev.log 2>/dev/null)
      LOGCAT_TXT=$( (logcat -d -v time -b main,system,crash 2>/dev/null || logcat -d -v time 2>/dev/null) | grep -i GameUnlocker | tail -n 200 )
      CRASH_TXT=$(sh ${MODDIR}/crash-log.sh)
      DAEMON_PID=$(pgrep -x gu_controller 2>/dev/null | head -1)
      ${JQ} -n --arg session "$SESSION_TXT" --arg prev "$PREV_TXT" --arg logcat "$LOGCAT_TXT" --arg crashes "$CRASH_TXT" --arg daemon_pid "$DAEMON_PID" '{success: true, session: $session, prev: $prev, logcat: $logcat, crashes: $crashes, daemon_pid: $daemon_pid}'
    `);
    return JSON.parse(out);
  },

  async backup_config() {
    const out = await ksuExec(`
      OUT_DIR="/sdcard/Download"
      if [ ! -d "$OUT_DIR" ] && [ -d /data/media/0/Download ]; then
        OUT_DIR="/data/media/0/Download"
      fi
      mkdir -p "$OUT_DIR" 2>/dev/null || true
      DEST="$OUT_DIR/GameUnlocker_config_backup.json"
      if cp -f "${CONFIG_FILE}" "$DEST" 2>/dev/null && [ -s "$DEST" ]; then
        ${JQ} -n --arg path "$DEST" '{success: true, path: $path}'
      else
        echo '{"success": false, "error": "Failed to export backup to Download"}'
      fi
    `);
    return JSON.parse(out);
  },

  async save_logs() {
    const out = await ksuExec(`
      OUT_DIR="/sdcard/Download"
      if [ ! -d "$OUT_DIR" ] && [ -d /data/media/0/Download ]; then
        OUT_DIR="/data/media/0/Download"
      fi
      mkdir -p "$OUT_DIR" 2>/dev/null || true
      DEST="$OUT_DIR/GameUnlocker_Logs_$(date +%Y%m%d_%H%M%S 2>/dev/null || echo latest).txt"
      {
        echo "=== GameUnlocker Session Log ==="
        [ -f /data/adb/gameunlocker/logs/session.log ] && cat /data/adb/gameunlocker/logs/session.log 2>/dev/null || echo "(no session log)"
        echo ""
        echo "=== Live Logcat (GameUnlocker) ==="
        (logcat -d -v time -b main,system,crash 2>/dev/null || logcat -d -v time 2>/dev/null) | grep -i GameUnlocker | tail -n 500
        echo ""
        echo "=== Game crashes ==="
        sh ${MODDIR}/crash-log.sh
      } > "$DEST" 2>/dev/null
      if [ -s "$DEST" ]; then
        ${JQ} -n --arg path "$DEST" '{success: true, path: $path}'
      else
        echo '{"success": false, "error": "Failed to write log file to Download"}'
      fi
    `);
    return JSON.parse(out);
  },

  async clear_logs() {
    const out = await ksuExec(`
      if rm -f /data/adb/gameunlocker/logs/session.log /data/adb/gameunlocker/logs/session.prev.log 2>/dev/null; then
        echo '{"success": true}'
      else
        echo '{"success": false, "error": "Failed to clear GameUnlocker log files"}'
      fi
    `);
    return JSON.parse(out);
  },
};

const READ_ONLY = new Set(['get_config', 'get_apps', 'get_device_info', 'generate_logs']);
const token = takeToken();

// The token stays in this tab only and is removed from the address bar.
function takeToken() {
  const fromUrl = new URLSearchParams(location.search).get('token');
  if (fromUrl) {
    sessionStorage.setItem('gu_token', fromUrl);
    history.replaceState(null, '', location.pathname + location.hash);
  }
  return fromUrl || sessionStorage.getItem('gu_token') || '';
}

async function callCgi(action, params, postBody) {
  const query = new URLSearchParams({ token, action, ...params });
  let response;
  try {
    response = await fetch(`cgi-bin/api.sh?${query}`, {
      method: READ_ONLY.has(action) ? 'GET' : 'POST',
      body: postBody ? JSON.stringify(postBody) : undefined,
    });
  } catch {
    throw new Error("This page has timed out. Open it again with the module's Action button.");
  }
  return response.json();
}

// Runs an action and throws if the module reports a problem.
export async function send(action, params = {}, postBody = null) {
  const result = inRootManager
    ? await commands[action](params, postBody)
    : await callCgi(action, params, postBody);
  if (result.error || result.success === false) {
    throw new Error(result.error || 'The module could not do that.');
  }
  return result;
}
