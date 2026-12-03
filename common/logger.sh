#!/system/bin/sh

GU_LOG_DIR="/data/adb/gameunlocker/logs"
GU_LOG_FILE="$GU_LOG_DIR/session.log"
GU_PREV_LOG="$GU_LOG_DIR/session.prev.log"

gu_init_logs() {
    mkdir -p "$GU_LOG_DIR" 2>/dev/null || return 1
    chmod 0755 /data/adb/gameunlocker "$GU_LOG_DIR" 2>/dev/null || true
    if [ -f "$GU_LOG_FILE" ] && [ -s "$GU_LOG_FILE" ]; then
        mv -f "$GU_LOG_FILE" "$GU_PREV_LOG" 2>/dev/null || true
    fi
    : > "$GU_LOG_FILE" 2>/dev/null || return 1
    chmod 0644 "$GU_LOG_FILE" 2>/dev/null || true
}

gu_log() {
    local comp="${1:-Core}"
    local msg="$2"
    local ts
    ts=$(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null || echo "00:00:00")
    log -p i -t "GameUnlocker" "[$comp] $msg" 2>/dev/null || true
    if [ -d "$GU_LOG_DIR" ] || mkdir -p "$GU_LOG_DIR" 2>/dev/null; then
        printf '[%s] [%s] %s\n' "$ts" "$comp" "$msg" >> "$GU_LOG_FILE" 2>/dev/null || true
    fi
}
