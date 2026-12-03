#!/system/bin/sh

MODDIR=${0%/*}
LOG_TAG="GameUnlocker/Uninstall"

_log()  { log -p i -t "$LOG_TAG" "$1" 2>/dev/null || true; }
_logw() { log -p w -t "$LOG_TAG" "$1" 2>/dev/null || true; }

_log "Uninstall cleanup starting"

_log "Stopping gu_controller daemon and WebUI server"
killall gu_controller 2>/dev/null || true
pkill -x gu_controller 2>/dev/null || true
pkill -f "httpd -f -p 127.0.0.1:" 2>/dev/null || true
pkill -f "httpd -p 127.0.0.1:" 2>/dev/null || true

_log "Resetting runtime properties"
if command -v resetprop >/dev/null 2>&1; then
    resetprop vendor.gpu.mode normal 2>/dev/null || true
    resetprop vendor.thermal.gaming.mode 0 2>/dev/null || true
else
    setprop vendor.gpu.mode normal 2>/dev/null || true
    setprop vendor.thermal.gaming.mode 0 2>/dev/null || true
fi

if grep -q "cpuinfo_spoof\|gameunlocker" /proc/mounts 2>/dev/null; then
    _log "Unmounting legacy /proc/cpuinfo spoof"
    umount /proc/cpuinfo 2>/dev/null || true
fi

_log "Removing temporary files"
rm -f  /data/local/tmp/gameunlocker_apps.json 2>/dev/null || true
rm -rf /data/local/tmp/gameunlocker           2>/dev/null || true
rm -rf /data/adb/gameunlocker                 2>/dev/null || true
rm -f  "$MODDIR/auth_token"                   2>/dev/null || true

_log "Uninstall cleanup complete"
