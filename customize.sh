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

# Keep the user's games and phones. The defaults of the installed version show what they
# removed or changed, so that the update leaves it that way.
OLD_DIR="/data/adb/modules/Game-Unlocker"
LAST_DEFAULTS="$OLD_DIR/config.default.json"
[ -f "$LAST_DEFAULTS" ] || LAST_DEFAULTS=""
cp "$MODPATH/config.json" "$MODPATH/config.default.json"
if [ -f "$OLD_DIR/config.json" ]; then
  # $LAST_DEFAULTS has no quotes on purpose: without that file jq gets two inputs and .[2] is null.
  if "$MODPATH/jq" -s '
    .[0] as $mine | .[1] as $new | .[2] as $last |
    (.[0].profiles * .[1].profiles) as $profiles |
    def merge(f): ($mine | f // []) + (($new | f // []) - ($last | f // [])) | unique;
    def has_rule($pattern): any(.routing_rules[]?; .pattern == $pattern);
    $mine + {
      profiles: $profiles,
      routing_rules: (
        [$mine.routing_rules[]? | . as $rule |
          if any($last.routing_rules[]?; . == $rule)
          then first($new.routing_rules[] | select(.pattern == $rule.pattern)) // $rule
          else $rule end] +
        [$new.routing_rules[] | .pattern as $pattern |
          select([$mine, $last] | any(has_rule($pattern)) | not)]
        | map(select(.profile as $name | $profiles | has($name)))),
      cpu_spoof: {blacklist: merge(.cpu_spoof.blacklist), with_cpu: merge(.cpu_spoof.with_cpu)},
      gpu_spoof: merge(.gpu_spoof)
    }
  ' "$OLD_DIR/config.json" "$MODPATH/config.default.json" $LAST_DEFAULTS > "$MODPATH/config.json" 2>/dev/null; then
    ui_print "- Merged existing config.json"
  else
    cp -af "$OLD_DIR/config.json" "$MODPATH/config.json"
    ui_print "- Preserved existing config.json"
  fi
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

for sh in service.sh post-fs-data.sh action.sh uninstall.sh crash-log.sh bug-report.sh game-scale.sh; do
  [ -f "$MODPATH/$sh" ] && set_perm "$MODPATH/$sh" 0 0 0755
done

ui_print "- Installation complete. Reboot to apply."
