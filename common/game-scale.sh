#!/system/bin/sh
# Sets the resolution a game draws at, through the game service of Android 12 and newer.
#   game-scale.sh <package> <scale>   one game, "full" undoes it
#   game-scale.sh                     every game in config.json, after a restart or a restored backup
MODDIR=${0%/*}
SCALED=/data/adb/gameunlocker/scaled_games
SDK=$(getprop ro.build.version.sdk)

ask_android() {
    case "$SDK:$2" in
        31:full|32:full) cmd game downscale disable "$1" ;;
        31:*|32:*) cmd game downscale "$2" "$1" ;;
        33:full)
            device_config delete game_overlay "$1"
            cmd game mode standard "$1"
            ;;
        33:*)
            device_config put game_overlay "$1" "mode=2,downscaleFactor=$2" || return 1
            # Android needs a moment to notice the new setting.
            cmd game mode performance "$1" || { sleep 1; cmd game mode performance "$1"; }
            ;;
        *:full) cmd game reset "$1" ;;
        *) cmd game set --downscale "$2" "$1" ;;
    esac
}

set_scale() {
    ask_android "$1" "$2" >/dev/null 2>&1 || return 1
    # The list is needed to undo the setting later, also after the module is removed.
    [ -d "${SCALED%/*}" ] || return 0
    others=$(grep -vxF "$1" "$SCALED" 2>/dev/null)
    {
        [ -z "$others" ] || echo "$others"
        [ "$2" = full ] || echo "$1"
    } > "$SCALED"
}

[ "$SDK" -ge 31 ] || exit 1

if [ -n "$2" ]; then
    set_scale "$1" "$2"
    exit
fi

for pkg in $(cat "$SCALED" 2>/dev/null); do
    set_scale "$pkg" full
done
"$MODDIR/jq" -r '.render_scale // {} | to_entries[] | "\(.key) \(.value)"' "$MODDIR/config.json" |
    while read -r pkg scale; do
        set_scale "$pkg" "$scale"
    done
exit 0
