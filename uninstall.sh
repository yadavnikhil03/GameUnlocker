#!/system/bin/sh

MODDIR=${0%/*}
LOG_TAG="GameUnlocker/Uninstall"

_log()  { log -p i -t "$LOG_TAG" "$1" 2>/dev/null || true; }
_logw() { log -p w -t "$LOG_TAG" "$1" 2>/dev/null || true; }

_log "Uninstall cleanup starting"
: > "$MODDIR/uninstalling" 2>/dev/null
sleep 5

is_module_daemon() {
    pid=$1
    [ -r "/proc/$pid/cmdline" ] || return 1
    CMDLINE=$(tr '\000' ' ' < "/proc/$pid/cmdline" 2>/dev/null)
    case "$CMDLINE" in
        "$MODDIR/gu_controller"|"$MODDIR/gu_controller "*) return 0 ;;
    esac
    return 1
}

module_daemon_running() {
    for pid in $(pgrep -x gu_controller 2>/dev/null); do
        if is_module_daemon "$pid"; then
            return 0
        fi
    done
    return 1
}

_log "Stopping GameUnlocker daemon"
DAEMON_STOPPED=1
for pid in $(pgrep -x gu_controller 2>/dev/null); do
    if is_module_daemon "$pid"; then
        kill -TERM "$pid" 2>/dev/null || true
    fi
done
if module_daemon_running; then
    tries=0
    while module_daemon_running && [ "$tries" -lt 5 ]; do
        sleep 1
        tries=$((tries + 1))
    done
    if module_daemon_running; then
        _logw "Daemon did not stop in time; saved performance settings may not be restored"
        DAEMON_STOPPED=0
    fi
fi

RESTORE_OK=0
if [ "$DAEMON_STOPPED" -eq 1 ] && [ -x "$MODDIR/gu_controller" ]; then
    if "$MODDIR/gu_controller" --restore >/dev/null 2>&1; then
        RESTORE_OK=1
    else
        _logw "Could not restore a persisted performance baseline; preserving recovery state"
    fi
elif [ "$DAEMON_STOPPED" -eq 1 ]; then
    _logw "Controller binary is unavailable for persisted performance recovery"
fi

PID_FILE="$MODDIR/webui_httpd.pid"
if [ -f "$PID_FILE" ]; then
    HTTPD_PID=$(cat "$PID_FILE" 2>/dev/null)
    case "$HTTPD_PID" in
        ''|*[!0-9]*) HTTPD_PID="" ;;
    esac
    if [ -n "$HTTPD_PID" ] && [ -r "/proc/$HTTPD_PID/cmdline" ]; then
        CMDLINE=$(tr '\000' ' ' < "/proc/$HTTPD_PID/cmdline" 2>/dev/null)
        case "$CMDLINE" in
            *"httpd -f -p 127.0.0.1:"*" -h $MODDIR/webroot"*)
                kill "$HTTPD_PID" 2>/dev/null || true
                ;;
        esac
    fi
fi

if grep -q "cpuinfo_spoof\|gameunlocker" /proc/mounts 2>/dev/null; then
    _log "Unmounting legacy /proc/cpuinfo spoof"
    umount /proc/cpuinfo 2>/dev/null || true
fi

# Android keeps the resolution of a game by itself. This may run early in the boot, before the
# game service is up, and the module folder is gone by then.
SCALED_GAMES=$(cat /data/adb/gameunlocker/scaled_games 2>/dev/null)
if [ -n "$SCALED_GAMES" ]; then
    GAME_SCALE=$(cat "$MODDIR/game-scale.sh")
    (
        tries=0
        until [ "$(getprop sys.boot_completed)" = "1" ] || [ "$tries" -ge 120 ]; do
            sleep 2
            tries=$((tries + 1))
        done
        for pkg in $SCALED_GAMES; do
            sh -c "$GAME_SCALE" game-scale.sh "$pkg" full
        done
    ) </dev/null >/dev/null 2>&1 &
fi

_log "Removing temporary files"
rm -f  /data/local/tmp/gameunlocker_apps.json 2>/dev/null || true
rm -rf /data/local/tmp/gameunlocker           2>/dev/null || true
if [ "$RESTORE_OK" -eq 1 ] || [ ! -f /data/adb/gameunlocker/perf_baseline ]; then
    rm -rf /data/adb/gameunlocker             2>/dev/null || true
else
    _logw "Leaving GameUnlocker recovery state in /data/adb/gameunlocker"
fi
rm -f  "$MODDIR/auth_token"                   2>/dev/null || true
rm -f  "$MODDIR/webui_httpd.pid"               2>/dev/null || true

_log "Uninstall cleanup complete"
