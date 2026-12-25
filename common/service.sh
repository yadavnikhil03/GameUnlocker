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

    # Left behind if the WebUI was closed in the middle of a save.
    rm -f "$MODDIR"/config.json.??????

    # Zygote may only read files labelled system_file.
    chcon u:object_r:system_file:s0 "$MODDIR/config.json" 2>/dev/null

    sh "$MODDIR/game-scale.sh" &

    if [ ! -x "$MODDIR/gu_controller" ]; then
        gu_log "Service" "ERROR: gu_controller binary missing or not executable"
        exit 1
    fi

    starts=0
    while [ ! -f "$MODDIR/uninstalling" ] && [ "$starts" -lt 5 ]; do
        starts=$((starts + 1))
        gu_log "Service" "Starting gu_controller (attempt $starts)"
        "$MODDIR/gu_controller" </dev/null >/dev/null 2>&1
        gu_log "Service" "gu_controller exited with code $?"
        sleep 10
    done
) </dev/null >/dev/null 2>&1 &

exit 0
