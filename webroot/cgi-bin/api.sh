#!/system/bin/sh
echo "Content-Type: application/json"
echo ""

MODDIR="/data/adb/modules/Game-Unlocker"
CONFIG_FILE="$MODDIR/config.json"
export PATH="$MODDIR:$PATH"

get_param() {
    printf '%s' "$QUERY_STRING" | tr '&' '\n' | grep "^$1=" | head -1 | cut -d= -f2-
}

TOKEN=$(get_param "token")
ACTION=$(get_param "action")
PKG=$(get_param "pkg")
PROFILE=$(get_param "profile")
MODE=$(get_param "mode")

if [ ! -f "$MODDIR/auth_token" ]; then
    echo '{"error": "Unauthorized access: auth token not initialized."}'
    exit 1
fi

EXPECTED_TOKEN=$(cat "$MODDIR/auth_token" 2>/dev/null)
if [ -z "$EXPECTED_TOKEN" ] || [ "$TOKEN" != "$EXPECTED_TOKEN" ]; then
    echo '{"error": "Unauthorized access. Invalid or missing token."}'
    exit 1
fi

urldecode() {
    local data
    data=$(printf '%s' "$1" | tr '+' ' ')
    printf '%s' "$data" | awk '{
        out = ""
        for (i = 1; i <= length($0); i++) {
            c = substr($0, i, 1)
            if (c == "%" && i + 2 <= length($0)) {
                hex = substr($0, i + 1, 2)
                if (hex ~ /^[0-9A-Fa-f]{2}$/) {
                    out = out sprintf("%c", strtonum("0x" hex))
                    i += 2
                    continue
                }
            }
            out = out c
        }
        printf "%s", out
    }'
}

is_valid_package() {
    printf '%s' "$1" | grep -Eq '^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z0-9_]+)+$'
}

is_valid_profile_name() {
    printf '%s' "$1" | grep -Eq '^[A-Z][A-Z0-9_]*$'
}

require_post() {
    if [ "$REQUEST_METHOD" != "POST" ]; then
        echo '{"success": false, "error": "POST method required"}'
        exit 0
    fi
}

require_jq() {
    if ! command -v jq > /dev/null 2>&1; then
        echo '{"success": false, "error": "jq not available"}'
        exit 0
    fi
}

validate_config() {
    jq -e '
        def valid_package:
            type == "string" and test("^[a-zA-Z][a-zA-Z0-9_]*([.][a-zA-Z0-9_]+)+$");
        def valid_profile:
            type == "object"
            and length > 0
            and all(.[]; type == "string")
            and any([
                .MANUFACTURER, .BRAND, .BRAND_FOR_DEVICE, .MODEL, .DEVICE, .PRODUCT,
                .FINGERPRINT, .BOARD, .HARDWARE, .GL_VENDOR, .GL_RENDERER, .SOC_MODEL,
                .SOC_MANUFACTURER, .SOC_ID, .ANDROID_VERSION, .SECURITY_PATCH
            ][]; type == "string" and length > 0);
        def valid_pattern:
            type == "string" and length > 0 and test("^[a-zA-Z0-9_.*?]+$");
        def valid_rule:
            type == "object"
            and (.type == "exact" or .type == "prefix" or .type == "suffix" or .type == "wildcard")
            and (if .type == "exact" then (.pattern | valid_package) else (.pattern | valid_pattern) end)
            and (.profile | type == "string" and test("^[A-Z][A-Z0-9_]*$"))
            and (.priority | type == "number" and floor == . and . >= -2147483648 and . <= 2147483647);
        . as $config
        | ($config.profiles | type == "object")
        and ($config.routing_rules | type == "array")
        and all($config.profiles | to_entries[];
            (.key | test("^[A-Z][A-Z0-9_]*$")) and (.value | valid_profile))
        and all($config.routing_rules[];
            . as $rule
            | ($rule | valid_rule) and ($config.profiles | has($rule.profile)))
        and (
            $config.cpu_spoof == null
            or ($config.cpu_spoof | type == "object"
                and ((.blacklist // []) | type == "array" and all(.[]; valid_package))
                and ((.with_cpu // []) | type == "array" and all(.[]; valid_package)))
        )
    ' "$1" >/dev/null 2>&1
}

# Run jq filter to a temp file and atomically replace config.json on success.
apply_jq_config() {
    local err_msg="$1"
    shift
    local tmp
    tmp=$(mktemp "$CONFIG_FILE.XXXXXX") || {
        printf '{"success": false, "error": "%s"}\n' "$err_msg"
        return
    }
    if jq "$@" "$CONFIG_FILE" > "$tmp" 2>/dev/null &&
       [ -s "$tmp" ] &&
       chmod 0644 "$tmp" &&
       mv -f "$tmp" "$CONFIG_FILE"; then
        echo '{"success": true}'
    else
        rm -f "$tmp"
        printf '{"success": false, "error": "%s"}\n' "$err_msg"
    fi
}

if [ "$ACTION" = "get_config" ]; then
    if [ -f "$CONFIG_FILE" ]; then
        cat "$CONFIG_FILE"
    else
        echo '{"error": "config.json not found"}'
    fi

elif [ "$ACTION" = "list_profiles" ]; then
    require_jq
    PROFILES=$(jq -r '[.profiles | keys[]]' "$CONFIG_FILE" 2>/dev/null)
    echo "{\"success\": true, \"profiles\": ${PROFILES:-[]}}"

elif [ "$ACTION" = "add_game" ]; then
    require_post
    require_jq
    if [ -z "$PKG" ] || [ -z "$PROFILE" ]; then
        echo '{"success": false, "error": "missing pkg or profile"}'
        exit 0
    fi
    PKG=$(urldecode "$PKG")
    PROFILE=$(urldecode "$PROFILE")
    is_valid_package "$PKG" || { echo '{"success": false, "error": "invalid package name"}'; exit 0; }
    is_valid_profile_name "$PROFILE" || { echo '{"success": false, "error": "invalid profile name"}'; exit 0; }

    EXISTING=$(jq -r --arg pkg "$PKG" '[.routing_rules[] | select(.pattern == $pkg)] | length' "$CONFIG_FILE" 2>/dev/null)
    if [ "$EXISTING" != "0" ] && [ -n "$EXISTING" ]; then
        echo '{"success": true, "message": "package already has a routing rule"}'
        exit 0
    fi

    PROFILE_EXISTS=$(jq -r --arg p "$PROFILE" '.profiles | has($p)' "$CONFIG_FILE" 2>/dev/null)
    if [ "$PROFILE_EXISTS" != "true" ]; then
        echo '{"success": false, "error": "profile not found"}'
        exit 0
    fi

    apply_jq_config "failed to update config" \
        --arg pkg "$PKG" --arg prof "$PROFILE" \
        '.routing_rules += [{"type": "exact", "pattern": $pkg, "profile": $prof, "priority": 50}]'

elif [ "$ACTION" = "remove_game" ]; then
    require_post
    require_jq
    [ -n "$PKG" ] || { echo '{"success": false, "error": "missing pkg"}'; exit 0; }
    PKG=$(urldecode "$PKG")
    is_valid_package "$PKG" || { echo '{"success": false, "error": "invalid package name"}'; exit 0; }

    apply_jq_config "failed to update config" \
        --arg pkg "$PKG" \
        '.routing_rules = [.routing_rules[] | select(.pattern != $pkg)]'

elif [ "$ACTION" = "toggle_cpu_list" ]; then
    require_post
    require_jq
    PKG=$(urldecode "$PKG")
    MODE=$(urldecode "$MODE")
    is_valid_package "$PKG" || { echo '{"success": false, "error": "invalid package name"}'; exit 0; }
    if [ "$MODE" != "with_cpu" ] && [ "$MODE" != "blacklist" ]; then
        echo '{"success": false, "error": "invalid mode"}'
        exit 0
    fi

    apply_jq_config "failed to update cpu_spoof" \
        --arg pkg "$PKG" --arg mode "$MODE" '
        .cpu_spoof = (.cpu_spoof // {"blacklist": [], "with_cpu": []}) |
        .cpu_spoof[$mode] = (
            if ((.cpu_spoof[$mode] // []) | index($pkg)) != null then
                [(.cpu_spoof[$mode] // [])[] | select(. != $pkg)]
            else
                ((.cpu_spoof[$mode] // []) + [$pkg])
            end
        )'

elif [ "$ACTION" = "add_profile" ]; then
    require_post
    require_jq
    BODY=$(cat)
    [ -n "$BODY" ] || { echo '{"success": false, "error": "no POST body"}'; exit 0; }

    PROFILE_NAME=$(printf '%s' "$BODY" | jq -r '.name // empty' 2>/dev/null)
    [ -n "$PROFILE_NAME" ] || { echo '{"success": false, "error": "missing profile name"}'; exit 0; }
    is_valid_profile_name "$PROFILE_NAME" || { echo '{"success": false, "error": "invalid profile name"}'; exit 0; }

    PROFILE_DATA=$(printf '%s' "$BODY" | jq -c 'del(.name)' 2>/dev/null)
    if ! printf '%s' "$BODY" | jq -e '
        def valid_profile:
            type == "object"
            and length > 0
            and all(.[]; type == "string")
            and any([
                .MANUFACTURER, .BRAND, .BRAND_FOR_DEVICE, .MODEL, .DEVICE, .PRODUCT,
                .FINGERPRINT, .BOARD, .HARDWARE, .GL_VENDOR, .GL_RENDERER, .SOC_MODEL,
                .SOC_MANUFACTURER, .SOC_ID, .ANDROID_VERSION, .SECURITY_PATCH
            ][]; type == "string" and length > 0);
        type == "object"
        and (.name | type == "string")
        and (del(.name) | valid_profile)
    ' >/dev/null 2>&1 || [ -z "$PROFILE_DATA" ]; then
        echo '{"success": false, "error": "invalid profile data"}'
        exit 0
    fi

    apply_jq_config "failed to save profile" \
        --arg name "$PROFILE_NAME" --argjson data "$PROFILE_DATA" \
        '.profiles[$name] = $data'

elif [ "$ACTION" = "delete_profile" ]; then
    require_post
    require_jq
    [ -n "$PROFILE" ] || { echo '{"success": false, "error": "missing profile"}'; exit 0; }
    PROFILE=$(urldecode "$PROFILE")
    is_valid_profile_name "$PROFILE" || { echo '{"success": false, "error": "invalid profile name"}'; exit 0; }

    apply_jq_config "failed to delete profile" \
        --arg prof "$PROFILE" \
        'del(.profiles[$prof]) | .routing_rules = [.routing_rules[] | select(.profile != $prof)]'

elif [ "$ACTION" = "get_apps" ]; then
    RAW_OUT=$(cmd package list packages -3 2>/dev/null)
    [ -n "$RAW_OUT" ] || RAW_OUT=$(pm list packages -3 2>/dev/null)
    RAW_PKGS=$(printf '%s\n' "$RAW_OUT" | tr -d '\r' | sed -n 's/^package://p' | sort -u)
    if command -v jq >/dev/null 2>&1; then
        printf '%s\n' "$RAW_PKGS" | jq -R -s '{success: true, apps: [split("\n")[] | select(length > 0) | {package: ., name: .}]}'
    else
        printf '%s\n' "$RAW_PKGS" | awk '
            BEGIN { printf "{\"success\":true,\"apps\":["; first=1 }
            length($0) > 0 {
                gsub(/["\\]/, "", $0)
                if (!first) printf ","
                printf "{\"package\":\"%s\",\"name\":\"%s\"}", $0, $0
                first=0
            }
            END { printf "]}\n" }
        '
    fi

elif [ "$ACTION" = "upload_config" ]; then
    require_post
    require_jq
    TMP=$(mktemp "$CONFIG_FILE.XXXXXX") || {
        echo '{"success": false, "error": "Failed to create temporary config"}'
        exit 0
    }
    if cat > "$TMP" && validate_config "$TMP"; then
        if chmod 0644 "$TMP" && mv -f "$TMP" "$CONFIG_FILE"; then
            echo '{"success": true}'
        else
            rm -f "$TMP"
            echo '{"success": false, "error": "Failed to replace config.json"}'
        fi
    else
        rm -f "$TMP"
        echo '{"success": false, "error": "Invalid config JSON schema"}'
    fi

elif [ "$ACTION" = "update_cloud_profiles" ]; then
    require_post
    require_jq
    CLOUD_URL="https://raw.githubusercontent.com/yadavnikhil03/GameUnlocker/main/cloud_profiles.json"
    TMP_CLOUD=$(mktemp)

    if command -v curl >/dev/null 2>&1; then
        curl -fsSL --proto =https --tlsv1.2 "$CLOUD_URL" > "$TMP_CLOUD" 2>/dev/null
    else
        wget -qO "$TMP_CLOUD" "$CLOUD_URL" 2>/dev/null
    fi

    if [ -s "$TMP_CLOUD" ] && jq -e '(.profiles | type == "object")' "$TMP_CLOUD" >/dev/null 2>&1; then
        TMP_MERGE=$(mktemp "$CONFIG_FILE.XXXXXX") || {
            rm -f "$TMP_CLOUD"
            echo '{"success": false, "error": "Failed to create temporary config"}'
            exit 0
        }
        if jq -s '
          (.[0].profiles * .[1].profiles) as $merged_profiles |
          ((.[1].routing_rules // []) + (.[0].routing_rules // []) | unique_by(.pattern)) as $merged_rules |
          .[0] | .profiles = $merged_profiles | .routing_rules = $merged_rules
        ' "$CONFIG_FILE" "$TMP_CLOUD" > "$TMP_MERGE" 2>/dev/null &&
           [ -s "$TMP_MERGE" ] &&
           validate_config "$TMP_MERGE" &&
           chmod 0644 "$TMP_MERGE" &&
           mv -f "$TMP_MERGE" "$CONFIG_FILE"; then
            echo '{"success": true}'
        else
            rm -f "$TMP_MERGE"
            echo '{"success": false, "error": "Failed to merge cloud profiles"}'
        fi
    else
        echo '{"success": false, "error": "Failed to fetch or parse cloud profiles"}'
    fi
    rm -f "$TMP_CLOUD"

elif [ "$ACTION" = "get_device_info" ]; then
    MODEL=$(getprop ro.product.model)
    BRAND=$(getprop ro.product.brand)
    ANDROID=$(getprop ro.build.version.release)
    SOC=$(getprop ro.soc.model)
    [ -z "$SOC" ] && SOC=$(getprop ro.board.platform)
    ACTIVE_GAMES=$(jq -r '[.routing_rules[].pattern] | length' "$CONFIG_FILE" 2>/dev/null || echo "0")
    jq -n \
        --arg model "$MODEL" \
        --arg brand "$BRAND" \
        --arg android "$ANDROID" \
        --arg soc "$SOC" \
        --argjson active_games "${ACTIVE_GAMES:-0}" \
        '{success: true, model: $model, brand: $brand, android: $android, soc: $soc, active_games: $active_games}'

elif [ "$ACTION" = "generate_logs" ]; then
    require_jq
    LOG_FILE="/data/adb/gameunlocker/logs/session.log"
    PREV_FILE="/data/adb/gameunlocker/logs/session.prev.log"
    SESSION_TXT=""
    PREV_TXT=""
    [ -f "$LOG_FILE" ] && SESSION_TXT=$(tail -n 300 "$LOG_FILE" 2>/dev/null)
    [ -f "$PREV_FILE" ] && PREV_TXT=$(tail -n 150 "$PREV_FILE" 2>/dev/null)
    LOGCAT_TXT=$( (logcat -d -v time -b main,system,crash 2>/dev/null || logcat -d -v time 2>/dev/null) | grep -i "GameUnlocker" | tail -n 200 )
    DAEMON_PID=$(pgrep -x gu_controller 2>/dev/null | head -1)
    jq -n \
        --arg session "$SESSION_TXT" \
        --arg prev "$PREV_TXT" \
        --arg logcat "$LOGCAT_TXT" \
        --arg daemon_pid "$DAEMON_PID" \
        '{success: true, session: $session, prev: $prev, logcat: $logcat, daemon_pid: $daemon_pid}'

elif [ "$ACTION" = "backup_config" ]; then
    require_post
    OUT_DIR="/sdcard/Download"
    if [ ! -d "$OUT_DIR" ] && [ -d /data/media/0/Download ]; then
        OUT_DIR="/data/media/0/Download"
    fi
    mkdir -p "$OUT_DIR" 2>/dev/null || true
    DEST="$OUT_DIR/GameUnlocker_config_backup.json"
    if cp -f "$CONFIG_FILE" "$DEST" 2>/dev/null && [ -s "$DEST" ]; then
        printf '{"success": true, "path": "%s"}\n' "$DEST"
    else
        echo '{"success": false, "error": "Failed to export backup to Download"}'
    fi

elif [ "$ACTION" = "save_logs" ]; then
    require_post
    LOG_FILE="/data/adb/gameunlocker/logs/session.log"
    OUT_DIR="/sdcard/Download"
    if [ ! -d "$OUT_DIR" ] && [ -d /data/media/0/Download ]; then
        OUT_DIR="/data/media/0/Download"
    fi
    mkdir -p "$OUT_DIR" 2>/dev/null || true
    DEST="$OUT_DIR/GameUnlocker_Logs_$(date +%Y%m%d_%H%M%S 2>/dev/null || echo latest).txt"
    {
        echo "=== GameUnlocker Session Log ==="
        [ -f "$LOG_FILE" ] && cat "$LOG_FILE" 2>/dev/null || echo "(no session log)"
        echo ""
        echo "=== Live Logcat (GameUnlocker) ==="
        (logcat -d -v time -b main,system,crash 2>/dev/null || logcat -d -v time 2>/dev/null) | grep -i "GameUnlocker" | tail -n 500
    } > "$DEST" 2>/dev/null
    if [ -s "$DEST" ]; then
        printf '{"success": true, "path": "%s"}\n' "$DEST"
    else
        echo '{"success": false, "error": "Failed to write log file to Download"}'
    fi

elif [ "$ACTION" = "clear_logs" ]; then
    require_post
    LOG_FILE="/data/adb/gameunlocker/logs/session.log"
    PREV_FILE="/data/adb/gameunlocker/logs/session.prev.log"
    if rm -f "$LOG_FILE" "$PREV_FILE" 2>/dev/null; then
        echo '{"success": true}'
    else
        echo '{"success": false, "error": "Failed to clear GameUnlocker log files"}'
    fi

else
    echo '{"error": "invalid action"}'
fi
