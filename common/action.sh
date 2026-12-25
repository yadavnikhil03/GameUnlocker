#!/system/bin/sh
MODDIR=${0%/*}
CONFIG_FILE="$MODDIR/config.json"
PID_FILE="$MODDIR/webui_httpd.pid"

echo "=========================================="
echo "    GameUnlocker App Manager              "
echo "=========================================="
if pgrep -x "gu_controller" >/dev/null 2>&1; then
    echo "Daemon  : RUNNING (pid=$(pgrep -x gu_controller | head -1))"
else
    echo "Daemon  : NOT RUNNING"
fi
echo "SELinux : $(getenforce 2>/dev/null || echo Unknown)"
echo "Starting WebUI Configuration..."

find_busybox() {

    for candidate in /data/adb/ksu/bin/busybox /data/adb/magisk/busybox /data/adb/ap/bin/busybox /system/bin/busybox; do

        if [ -f "$candidate" ] && [ -x "$candidate" ]; then

            if "$candidate" true >/dev/null 2>&1; then
                echo "$candidate"
                return 0
            fi
        fi
    done

    if command -v busybox >/dev/null 2>&1; then
        sys_bb=$(command -v busybox)

        if "$sys_bb" true >/dev/null 2>&1; then
            echo "$sys_bb"
            return 0
        fi
    fi
    return 1
}

is_module_httpd() {
    pid="$1"
    case "$pid" in
        ''|*[!0-9]*) return 1 ;;
    esac
    [ -r "/proc/$pid/cmdline" ] || return 1
    cmdline=$(tr '\000' ' ' < "/proc/$pid/cmdline" 2>/dev/null)
    case "$cmdline" in
        *"httpd -f -p 127.0.0.1:"*" -h $MODDIR/webroot"*) return 0 ;;
    esac
    return 1
}

stop_previous_webui() {
    [ -f "$PID_FILE" ] || return 0
    old_pid=$(cat "$PID_FILE" 2>/dev/null)
    if is_module_httpd "$old_pid"; then
        kill "$old_pid" 2>/dev/null || true
    fi
    rm -f "$PID_FILE"
}

stop_previous_webui

generate_random_port() {

    if [ -c "/dev/urandom" ]; then
        PORT=$(od -An -N2 -tu2 /dev/urandom | tr -d ' ')
        PORT=$((6000 + (PORT % 4000)))
    else
        PORT=$((6000 + ($(date +%s) % 4000)))
    fi
    echo "$PORT"
}

if pm list packages 2>/dev/null | grep -q "io.github.a13e300.ksuwebui"; then
    echo "Launching natively inside KSUWebUI App..."
    am start --user 0 -n "io.github.a13e300.ksuwebui/.WebUIActivity" -e id "Game-Unlocker" >/dev/null 2>&1
    exit 0
fi

# WebUI X, under its newer and its older package name. A missing app is an error for "am start".
for app in com.dergoogler.mmrl.webuix com.dergoogler.mmrl.wx; do
    if am start --user 0 -n "$app/.ui.activity.webui.WebUIActivity" -e MOD_ID "Game-Unlocker" 2>&1 | grep -qi "error"; then
        continue
    fi
    echo "Opened in WebUI X."
    exit 0
done

BB=$(find_busybox)

if [ -z "$BB" ]; then
    echo "Error: Busybox not found! Cannot start WebUI."
    exit 1
fi

RANDOM_PORT=$(generate_random_port)

AUTH_TOKEN=$(od -An -N16 -tx1 /dev/urandom | tr -d ' \n')
echo "$AUTH_TOKEN" > "$MODDIR/auth_token"
chmod 0600 "$MODDIR/auth_token"

chmod -R 0755 "$MODDIR/webroot/cgi-bin"

BB_DIR=$($BB dirname "$BB")
export PATH="$BB_DIR:$PATH"

echo "Starting background server and opening browser..."

(
    "$BB" httpd -f -p 127.0.0.1:$RANDOM_PORT -h "$MODDIR/webroot" </dev/null >/dev/null 2>&1 &
    HTTPD_PID=$!
    printf '%s\n' "$HTTPD_PID" > "$PID_FILE"
    chmod 0600 "$PID_FILE" 2>/dev/null
    sleep 300
    if is_module_httpd "$HTTPD_PID"; then
        kill "$HTTPD_PID" >/dev/null 2>&1 || true
    fi
    if [ "$(cat "$PID_FILE" 2>/dev/null)" = "$HTTPD_PID" ]; then
        rm -f "$PID_FILE"
    fi
    if [ "$(cat "$MODDIR/auth_token" 2>/dev/null)" = "$AUTH_TOKEN" ]; then
        rm -f "$MODDIR/auth_token"
    fi
) </dev/null >/dev/null 2>&1 &

sleep 1
am start --user 0 -a android.intent.action.VIEW -d "http://127.0.0.1:$RANDOM_PORT?token=$AUTH_TOKEN" >/dev/null 2>&1

echo ""
echo "Done! The WebUI should now be open."
exit 0
