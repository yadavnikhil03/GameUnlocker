#!/system/bin/sh
MODDIR=${0%/*}
[ -f "$MODDIR/logger.sh" ] && . "$MODDIR/logger.sh"

gu_log "Service" "Waiting for sys.boot_completed"
until [ "$(getprop sys.boot_completed)" = "1" ]; do
    sleep 2
done

if [ -x "$MODDIR/gu_controller" ]; then
    if ! pgrep -x "gu_controller" >/dev/null 2>&1; then
        "$MODDIR/gu_controller" </dev/null >/dev/null 2>&1 &
        gu_log "Service" "Started gu_controller daemon (pid=$!)"
    else
        gu_log "Service" "gu_controller already running"
    fi
else
    gu_log "Service" "ERROR: gu_controller binary missing or not executable"
fi

exit 0
