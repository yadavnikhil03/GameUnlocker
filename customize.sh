#!/system/bin/sh

SKIPMOUNT=true
PROPFILE=false
POSTFSDATA=true
LATESTARTSERVICE=true
SKIPUNZIP=1

Market_Name=$(getprop ro.product.marketname)
[ -z "$Market_Name" ] && Market_Name="$(getprop ro.product.brand) $(getprop ro.product.model)"
Device=$(getprop ro.product.device)
Model=$(getprop ro.product.model)
Version=$(getprop ro.build.version.incremental)
Android=$(getprop ro.build.version.release)
Android_SDK=$(getprop ro.build.version.sdk)
CPU_ABI=$(getprop ro.product.cpu.abi)

MOD_VER=$(unzip -p "$ZIPFILE" module.prop 2>/dev/null | grep '^version=' | cut -d= -f2- | tr -d '\r')

print_modname() {
  ui_print "**********************************"
  ui_print "  Game Unlocker ${MOD_VER:-v2.3.0-beta.3}"
  ui_print "**********************************"
  ui_print "- Device  : $Market_Name ($Model / $Device)"
  ui_print "- Android : $Android (SDK $Android_SDK)"
  ui_print "- Build   : $Version"
  ui_print "- ABI     : $CPU_ABI"
}

abort_missing_zygisk() {
  ui_print "! Missing Zygisk binary: $1"
  ui_print "! Use a complete release ZIP for $CPU_ABI."
  abort
}

check_root() {
  local sol=""
  if [ "$APATCH" = "true" ]; then
    sol="APatch"
  elif [ "$KSU" = "true" ]; then
    sol="KernelSU"
  elif [ -n "$MAGISK_VER_CODE" ]; then
    sol="Magisk"
  else
    local count=0
    command -v apd    >/dev/null 2>&1 && { sol="APatch";   count=$((count + 1)); }
    command -v ksud   >/dev/null 2>&1 && { sol="KernelSU"; count=$((count + 1)); }
    command -v magisk >/dev/null 2>&1 && { sol="Magisk";   count=$((count + 1)); }
    if [ "$count" -gt 1 ]; then
      return 1
    elif [ "$count" -eq 0 ]; then
      return 1
    fi
  fi
  echo "$sol"
}

check_zygisk_implementation() {
  local mod=""
  for mod in zygisksu rezygisk neozygisk zygisk_next; do
    if [ -d "/data/adb/modules/$mod" ] && [ ! -f "/data/adb/modules/$mod/disable" ]; then
      ui_print "- Zygisk: standalone ($mod)"
      return 0
    fi
  done

  if [ "$ROOT_SOL" = "Magisk" ]; then
    local magisk_zygisk
    magisk_zygisk=$(magisk --sqlite "SELECT value FROM settings WHERE key='zygisk';" 2>/dev/null | cut -d= -f2)
    if [ "$magisk_zygisk" = "1" ]; then
      ui_print "- Zygisk: built-in Magisk (ZygiskNext/ReZygisk recommended)"
      return 0
    fi
  fi

  ui_print "! No active Zygisk implementation found for $ROOT_SOL."
  ui_print "! Install ZygiskNext, ReZygisk, or NeoZygisk first."
  abort
}

print_modname

ROOT_SOL=$(check_root) || {
  ui_print "! Could not tell which root solution is active (Magisk/KSU/APatch)."
  abort
}
ui_print "- Root: $ROOT_SOL"

check_zygisk_implementation

if [ -n "$Android_SDK" ] && [ "$Android_SDK" -lt 31 ] 2>/dev/null; then
  ui_print "! Android $Android (SDK $Android_SDK) is unsupported (requires SDK 31+)."
  abort
fi

ui_print "- Extracting module files..."
unzip -o "$ZIPFILE" \
  'module.prop' \
  'uninstall.sh' \
  'common/*' \
  'zygisk/*' \
  'webroot/*' \
  'gu_controller_arm*' \
  'jq_arm*' \
  -d "$MODPATH" >&2

[ -d "$MODPATH/zygisk" ] || abort_missing_zygisk "$MODPATH/zygisk/<abi>.so"

case "$CPU_ABI" in
  arm64-v8a)
    [ -f "$MODPATH/zygisk/arm64-v8a.so" ] || abort_missing_zygisk "$MODPATH/zygisk/arm64-v8a.so"
    mv "$MODPATH/gu_controller_arm64" "$MODPATH/gu_controller" 2>/dev/null || true
    rm -f "$MODPATH/gu_controller_armv7" 2>/dev/null || true
    mv "$MODPATH/jq_arm64" "$MODPATH/jq" 2>/dev/null || true
    rm -f "$MODPATH/jq_armv7" 2>/dev/null || true
    ;;
  armeabi-v7a|armeabi)
    [ -f "$MODPATH/zygisk/armeabi-v7a.so" ] || abort_missing_zygisk "$MODPATH/zygisk/armeabi-v7a.so"
    mv "$MODPATH/gu_controller_armv7" "$MODPATH/gu_controller" 2>/dev/null || true
    rm -f "$MODPATH/gu_controller_arm64" 2>/dev/null || true
    mv "$MODPATH/jq_armv7" "$MODPATH/jq" 2>/dev/null || true
    rm -f "$MODPATH/jq_arm64" 2>/dev/null || true
    ;;
  *)
    ui_print "! Unsupported ABI: $CPU_ABI (requires arm64-v8a or armeabi-v7a)."
    abort
    ;;
esac

# Needed for the config merge below; ZIP tools may drop the executable bit.
chmod 0755 "$MODPATH/jq" 2>/dev/null

mv "$MODPATH"/common/* "$MODPATH/" 2>/dev/null || true
rmdir "$MODPATH/common" 2>/dev/null || true
touch "$MODPATH/skip_mount" 2>/dev/null || true

# Preserve user rules/profiles across module upgrades.
OLD_CFG="/data/adb/modules/Game-Unlocker/config.json"
if [ -f "$OLD_CFG" ] && [ -f "$MODPATH/config.json" ]; then
  if [ -x "$MODPATH/jq" ] && "$MODPATH/jq" empty "$OLD_CFG" >/dev/null 2>&1; then
    TMP_CFG="$MODPATH/config.merged.json"
    if "$MODPATH/jq" -s '
      (.[0].profiles * .[1].profiles) as $p |
      ((.[0].routing_rules // []) + (.[1].routing_rules // []) | unique_by(.pattern)) as $r |
      {
        profiles: $p,
        routing_rules: $r,
        cpu_spoof: {
          blacklist: (((.[0].cpu_spoof.blacklist // []) + (.[1].cpu_spoof.blacklist // [])) | unique),
          with_cpu: (((.[0].cpu_spoof.with_cpu // []) + (.[1].cpu_spoof.with_cpu // [])) | unique)
        },
        gpu_spoof: (((.[0].gpu_spoof // []) + (.[1].gpu_spoof // [])) | unique)
      }
    ' "$OLD_CFG" "$MODPATH/config.json" > "$TMP_CFG" 2>/dev/null && [ -s "$TMP_CFG" ]; then
      mv "$TMP_CFG" "$MODPATH/config.json"
      ui_print "- Merged existing config.json"
    else
      rm -f "$TMP_CFG"
      cp -af "$OLD_CFG" "$MODPATH/config.json"
      ui_print "- Preserved existing config.json"
    fi
  else
    cp -af "$OLD_CFG" "$MODPATH/config.json"
    ui_print "- Preserved existing config.json"
  fi
fi

if [ -f "$MODPATH/config.json" ]; then
  chmod 0644 "$MODPATH/config.json"
else
  ui_print "! Warning: config.json missing"
fi

SELINUX=$(getenforce 2>/dev/null || echo "Unknown")
ui_print "- SELinux: $SELINUX"

set_perm_recursive "$MODPATH"         0 0 0755 0644
set_perm_recursive "$MODPATH/zygisk"  0 0 0755 0644
set_perm_recursive "$MODPATH/webroot" 0 0 0755 0644

for bin in gu_controller jq; do
  [ -f "$MODPATH/$bin" ] && set_perm "$MODPATH/$bin" 0 0 0755
done
[ -f "$MODPATH/webroot/cgi-bin/api.sh" ] && set_perm "$MODPATH/webroot/cgi-bin/api.sh" 0 0 0755

for sh in service.sh post-fs-data.sh action.sh uninstall.sh crash-log.sh; do
  [ -f "$MODPATH/$sh" ] && set_perm "$MODPATH/$sh" 0 0 0755
done

ui_print "- Installation complete. Reboot to apply."
