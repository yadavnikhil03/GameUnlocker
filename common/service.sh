#!/system/bin/sh
MODDIR=${0%/*}
[ -f "$MODDIR/logger.sh" ] && . "$MODDIR/logger.sh"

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
           ! "$MODDIR/gu_controller" --status >/dev/null 2>&1; then
            "$MODDIR/gu_controller" </dev/null >/dev/null 2>&1 &
            sleep 1
            if "$MODDIR/gu_controller" --status >/dev/null 2>&1; then
                gu_log "Service" "gu_controller daemon is responsive"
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
