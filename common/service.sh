#!/system/bin/sh
MODDIR=${0%/*}
[ -f "$MODDIR/logger.sh" ] && . "$MODDIR/logger.sh"

is_module_daemon() {
    pid=$1
    [ -r "/proc/$pid/cmdline" ] || return 1
    cmdline=$(tr '\000' ' ' < "/proc/$pid/cmdline" 2>/dev/null)
    case "$cmdline" in
        "$MODDIR/gu_controller"|"$MODDIR/gu_controller "*) return 0 ;;
    esac
    return 1
}

module_daemon_running() {
    for pid in $(pgrep -x "gu_controller" 2>/dev/null); do
        if is_module_daemon "$pid"; then
            return 0
        fi
    done
    return 1
}

(
    gu_log "Service" "Waiting for sys.boot_completed"
    tries=0
    until [ "$(getprop sys.boot_completed)" = "1" ] ||
          [ -f "$MODDIR/uninstalling" ] || [ "$tries" -ge 120 ]; do
        sleep 2
        tries=$((tries + 1))
    done
    [ -f "$MODDIR/uninstalling" ] && exit 0

    while [ ! -f "$MODDIR/uninstalling" ]; do
        if [ ! -f "$MODDIR/uninstalling" ] &&
           [ -x "$MODDIR/gu_controller" ] &&
           ! module_daemon_running; then
            "$MODDIR/gu_controller" </dev/null >/dev/null 2>&1 &
            daemon_pid=$!
            sleep 1
            if kill -0 "$daemon_pid" 2>/dev/null; then
                gu_log "Service" "Started gu_controller daemon (pid=$daemon_pid)"
            else
                gu_log "Service" "ERROR: gu_controller exited during startup"
            fi
        elif [ ! -x "$MODDIR/gu_controller" ]; then
            gu_log "Service" "ERROR: gu_controller binary missing or not executable"
        fi
        sleep 5
    done
) </dev/null >/dev/null 2>&1 &

exit 0
