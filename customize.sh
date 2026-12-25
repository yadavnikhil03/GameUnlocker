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
# The root manager sets API and ARCH. In recovery, getprop describes the recovery instead of the phone.
Android_SDK=${API:-$(getprop ro.build.version.sdk)}

MOD_VER=$(unzip -p "$ZIPFILE" module.prop 2>/dev/null | grep '^version=' | cut -d= -f2- | tr -d '\r')

print_modname() {
  ui_print "**********************************"
  ui_print "  Game Unlocker $MOD_VER"
  ui_print "**********************************"
  ui_print "- Device  : $Market_Name ($Model / $Device)"
  ui_print "- Android : $Android (SDK $Android_SDK)"
  ui_print "- Build   : $Version"
  ui_print "- CPU     : $ARCH"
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
  local mod
  for mod in zygisksu rezygisk neozygisk zygisk_next; do
    mod="/data/adb/modules/$mod"
    if [ -d "$mod" ] && [ ! -f "$mod/disable" ] && [ ! -f "$mod/remove" ]; then
      ui_print "- Zygisk: $(sed -n 's/^name=//p' "$mod/module.prop" 2>/dev/null)"
      return
    fi
  done

  if [ "$ROOT_SOL" != "Magisk" ]; then
    ui_print "! $ROOT_SOL needs a Zygisk module."
    ui_print "! Install ReZygisk, NeoZygisk or Zygisk Next, then install this again."
    abort
  fi
  # Magisk only answers while Android is running.
  if [ "$BOOTMODE" != "true" ]; then
    ui_print "- Zygisk: cannot be checked in recovery. Turn it on in Magisk if it is off."
    return
  fi
  if [ "$(magisk --sqlite "SELECT value FROM settings WHERE key='zygisk';" 2>/dev/null)" != "value=1" ]; then
    ui_print "! Zygisk is off."
    ui_print "! Turn it on in the settings of Magisk 24 or newer, then install this again."
    abort
  fi
  ui_print "- Zygisk: built into Magisk"
}

print_modname

if [ "$Android_SDK" -lt 26 ] 2>/dev/null; then
  ui_print "! Android 8 or newer is needed."
  abort
fi

case "$ARCH" in
  arm|arm64|x64) ;;
  *)
    ui_print "! There is no build for this CPU ($ARCH)."
    abort
    ;;
esac

ROOT_SOL=$(check_root) || {
  ui_print "! Could not tell which root solution is active (Magisk/KSU/APatch)."
  abort
}
ui_print "- Root: $ROOT_SOL"

check_zygisk_implementation

ui_print "- Extracting module files..."
unzip -o "$ZIPFILE" \
  'module.prop' \
  'uninstall.sh' \
  'common/*' \
  'zygisk/*' \
  'webroot/*' \
  "gu_controller_$ARCH" \
  "jq_$ARCH" \
  -d "$MODPATH" >&2

for bin in gu_controller jq; do
  mv "$MODPATH/${bin}_$ARCH" "$MODPATH/$bin" || abort "! This ZIP is incomplete, download it again."
done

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
