#!/usr/bin/env bash
# Usage: bash qt/tests/receiver-exit.sh [path-to-uiplay-qt]
set -euo pipefail

# Never send Quit or read player state on the user's session bus.
dbus-run-session -- bash -euo pipefail -s -- "$(realpath "${1:-qt/build/uiplay-qt}")" <<'TEST'
work=$(mktemp -d)
cleanup() {
    if [[ -n "${app:-}" ]]; then kill "$app" 2>/dev/null || true; fi
    if [[ -f "$work/pid" ]]; then kill "$(cat "$work/pid")" 2>/dev/null || true; fi
    rm -rf "$work"
}
trap cleanup EXIT
mkdir -p "$work/bin" "$work/uiplay"
echo '{"Provider":"uxplay"}' > "$work/uiplay/settings.json"
ln -s "$(command -v stdbuf)" "$work/bin/stdbuf"
mkfifo "$work/updates"
exec 3<> "$work/updates"
cat > "$work/bin/uxplay" <<'RECEIVER'
#!/bin/sh
echo $$ > "$HOME/pid"
printf 'dacp-id=fixture\nactive-remote=test\n' > "$HOME/uiplay/uxplay.dacp"
echo 'Accepted IPv4 client on socket 11, port 43102'
echo 'connection request from Phone with deviceID = Device1'
echo 'Client identified as User-Agent: AirPlay'
echo 'Title: Test track'
echo 'audio progress (min:sec): 0:27; remaining: 0:33; track length 1:00'
exec /bin/cat "$HOME/updates"
RECEIVER
chmod +x "$work/bin/uxplay"

env -u FLATPAK_ID -u KDE_FULL_SESSION PATH="$work/bin" HOME="$work" \
    XDG_CURRENT_DESKTOP= XDG_CONFIG_HOME="$work" XDG_RUNTIME_DIR="$work" \
    QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$1" 3>&- &
app=$!
player=(org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player)
expect_property() {
    for ((i = 0; i < 100; i++)); do
        actual=$(busctl --user get-property "${player[@]}" "$1" 2>/dev/null || true)
        [[ "$actual" == "$2" ]] && return 0
        sleep 0.05
    done
    echo "Expected $1 to be $2, got $actual" >&2
    return 1
}
expect_property PlaybackStatus 's "Playing"'
expect_property Position 'x 27000000'
test -s "$work/uiplay/uxplay.dacp"
# A secondary connection can come and go while the original is playing.
echo 'Accepted IPv6 client on socket 12, port 43103' >&3
echo 'Connection closed on socket 12' >&3
echo 'audio progress (min:sec): 0:28; remaining: 0:32; track length 1:00' >&3
expect_property Position 'x 28000000'
expect_property CanPlay 'b true'

echo 'Connection closed on socket 11' >&3
expect_property PlaybackStatus 's "Stopped"'
expect_property Position 'x 0'
expect_property CanPlay 'b false'
test ! -e "$work/uiplay/uxplay.dacp"

# The same receiver process can accept another client after disconnect.
echo 'Accepted IPv4 client on socket 11' >&3
echo 'connection request from Phone with deviceID = Device1' >&3
echo 'Title: Another track' >&3
echo 'audio progress (min:sec): 0:03; remaining: 0:57; track length 1:00' >&3
expect_property PlaybackStatus 's "Playing"'
expect_property Position 'x 3000000'
printf 'dacp-id=fixture\nactive-remote=test\n' > "$work/uiplay/uxplay.dacp"
kill "$(cat "$work/pid")"
rm "$work/pid"
expect_property PlaybackStatus 's "Stopped"'
expect_property Position 'x 0'
expect_property CanPlay 'b false'
test ! -e "$work/uiplay/uxplay.dacp"
TEST
