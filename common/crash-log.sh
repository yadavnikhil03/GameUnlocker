#!/system/bin/sh
# Prints the recent crashes and kills of the games in config.json, for the log page.
MODDIR=${0%/*}

GAMES=$("$MODDIR/jq" -r '[.routing_rules[].pattern, .cpu_spoof.with_cpu[]?, .gpu_spoof[]?] | unique | join(" ")' \
    "$MODDIR/config.json" 2>/dev/null)
[ -n "$GAMES" ] || exit 0

# One crash spans many lines that share a pid. Keep it only if one of them names a game,
# so that crashes of other apps stay private.
logcat -b crash -d -v time 2>/dev/null | awk -v games="$GAMES" '
    BEGIN { count = split(games, game, " ") }
    match($0, /\( *[0-9]+\)/) {
        id = substr($0, RSTART, RLENGTH)
        if (!(id in text)) order[++blocks] = id
        text[id] = text[id] $0 "\n"
        for (i = 1; i <= count; i++) if (index($0, game[i])) wanted[id] = 1
    }
    END { for (i = 1; i <= blocks; i++) if (order[i] in wanted) printf "%s", text[order[i]] }
' | tail -n 200

logcat -b events,system,main -d -v time 2>/dev/null |
    grep -E 'am_proc_died|am_kill|am_crash|am_anr|has died|lowmemorykiller|lmkd' |
    grep -F "$(printf '%s' "$GAMES" | tr ' ' '\n')" | tail -n 40

# Android 11 and newer remember why each app last closed, also after a restart. This is the only
# trace if a game ran out of memory or has its own crash handler. Reason 10 is the user closing it.
dumpsys activity exit-info 2>/dev/null | awk -v games="$GAMES" '
    BEGIN { count = split(games, game, " "); for (i = 1; i <= count; i++) known[game[i]] = 1 }
    { sub(/^ +/, ""); sub(/\r$/, "") }
    /^package: / { pkg = $2; shown = 0 }
    !(pkg in known) { next }
    /^timestamp=/ { time = $1 " " $2 }
    /^process=/ { process = $0 }
    /^importance=/ { memory = $2 " " $3 }
    /^description=/ && process !~ / reason=10 / && shown++ < 5 { print time, process, memory, $0 }
'
exit 0
