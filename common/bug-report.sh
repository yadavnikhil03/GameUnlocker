#!/system/bin/sh
# Prints everything a bug report needs, for the Save button on the log page.
MODDIR=${0%/*}
LOG_DIR=/data/adb/gameunlocker/logs

root_manager() {
    if [ -d /data/adb/ksu ]; then echo "KernelSU $(/data/adb/ksud -V 2>/dev/null)"
    elif [ -d /data/adb/ap ]; then echo "APatch $(/data/adb/apd -V 2>/dev/null)"
    else echo "Magisk $(magisk -v 2>/dev/null)"
    fi
}

zygisk_module() {
    for mod in zygisksu rezygisk neozygisk zygisk_next; do
        mod=/data/adb/modules/$mod
        [ -d "$mod" ] && [ ! -f "$mod/disable" ] || continue
        echo "$(sed -n 's/^name=//p' "$mod/module.prop") $(sed -n 's/^version=//p' "$mod/module.prop")"
        return
    done
    echo "no module, so Magisk's own or none"
}

# Only games that are set up and installed, never the rest of the app list. The module log names
# a game only by its uid.
game_setup() {
    pm list packages -U 2>/dev/null | tr -d '\r' | "$MODDIR/jq" -R -s -r --slurpfile config "$MODDIR/config.json" '
        ([split("\n")[] | ltrimstr("package:") | split(" uid:") | select(.[0]) | {(.[0]): .[1]}] | add // {}) as $uids | $config[0] as $c |
        ([$c.routing_rules[]? | {(.pattern): .profile}] | add // {}) as $phones |
        ($phones | keys) + ($c.cpu_spoof.with_cpu // []) + ($c.render_scale // {} | keys) | unique[] |
        . as $pkg | select($uids | has($pkg)) |
        [$phones[$pkg] // "own phone",
         (if $c.gpu_spoof // [] | index($pkg) then "graphics name" else empty end),
         (if $c.cpu_spoof.with_cpu // [] | index($pkg) then "processor name" else empty end),
         ($c.render_scale[$pkg]? // empty | "resolution \(.)"),
         (if $c.cpu_spoof.blacklist // [] | index($pkg) then "LEFT ALONE" else empty end)] |
        "\($pkg) (uid \($uids[$pkg] // "unknown")): \(join(", "))"'
}

echo "=== Phone ==="
echo "Module:  $(sed -n 's/^version=//p' "$MODDIR/module.prop")"
echo "Phone:   $(getprop ro.product.manufacturer) $(getprop ro.product.model)"
echo "Android: $(getprop ro.build.version.release) (API $(getprop ro.build.version.sdk), $(getprop ro.product.cpu.abi))"
echo "Chip:    $(getprop ro.soc.manufacturer) $(getprop ro.soc.model) ($(getprop ro.board.platform))"
echo "GPU:     $(dumpsys SurfaceFlinger 2>/dev/null | sed -n 's/^ *GLES: *//p' | head -1)"
echo "Memory:  $(awk '/^Mem(Total|Available):/ { printf "%s %d MB  ", $1, $2 / 1024 }' /proc/meminfo)"
echo "Root:    $(root_manager)"
echo "Zygisk:  $(zygisk_module)"
echo
echo "=== Games ==="
game_setup
echo
echo "=== Game crashes ==="
sh "$MODDIR/crash-log.sh"
echo
echo "=== Module log ==="
cat "$LOG_DIR/session.log" 2>/dev/null || echo "(empty)"
echo
echo "=== Games log ==="
# By tag, because other apps' lines can name the module next to things that are private.
logcat -d -v time -b main,system,crash 2>/dev/null | grep '^[^(]*/GameUnlocker *(' | tail -n 500
exit 0
