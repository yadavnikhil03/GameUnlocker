#!/system/bin/sh
MODDIR=${0%/*}
[ -f "$MODDIR/logger.sh" ] && . "$MODDIR/logger.sh"

rm -f "$MODDIR/uninstalling" 2>/dev/null
gu_init_logs
rm -f "$MODDIR/auth_token" 2>/dev/null

MOD_VER=$(grep '^version=' "$MODDIR/module.prop" 2>/dev/null | cut -d= -f2-)
gu_log "PostFS" "Session started (version=${MOD_VER:-unknown}, pid=$$)"
gu_log "PostFS" "Device=$(getprop ro.product.brand) $(getprop ro.product.model) Android=$(getprop ro.build.version.release) ABI=$(getprop ro.product.cpu.abi)"
gu_log "PostFS" "SELinux=$(getenforce 2>/dev/null || echo Unknown)"
gu_log "PostFS" "post-fs-data completed"
