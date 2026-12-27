#!/usr/bin/env bash
# Usage: bash qt/tests/playback-progress.sh [path-to-uiplay-qt]
set -euo pipefail
dbus-run-session -- bash -euo pipefail -s -- "$(realpath "${1:-qt/build/uiplay-qt}")" <<'TEST'
work=$(mktemp -d)
cleanup() {
    if [[ -n "${app:-}" ]]; then
        kill "$app" 2>/dev/null || true
        wait "$app" 2>/dev/null || true
    fi
    rm -rf "$work"
}
trap cleanup EXIT
mkdir -p "$work/bin" "$work/uiplay"
echo '{"Provider":"uxplay"}' > "$work/uiplay/settings.json"
ln -s "$(command -v stdbuf)" "$work/bin/stdbuf"
mkfifo "$work/updates"
exec 3<> "$work/updates"
printf '%s\n' '#!/bin/sh' 'exec /bin/cat "$HOME/updates"' > "$work/bin/uxplay"
chmod +x "$work/bin/uxplay"
env -u FLATPAK_ID -u KDE_FULL_SESSION PATH="$work/bin" HOME="$work" \
    XDG_CURRENT_DESKTOP= XDG_CONFIG_HOME="$work" XDG_RUNTIME_DIR="$work" \
    QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$1" 3>&- &
app=$!

expect_property() {
    local actual
    for ((i = 0; i < 140; i++)); do
        actual=$(busctl --user get-property org.mpris.MediaPlayer2.UiPlay \
            /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player "$1" 2>/dev/null || true)
        [[ "$actual" == "$2" ]] && return 0
        sleep 0.05
    done
    echo "Expected $1 to be $2, got $actual" >&2
    exit 1
}
progress() {
    echo "audio progress (min:sec): $1; remaining: 0:30; track length 1:00" >&3
}

echo 'Title: Test track' >&3
progress 0:01
expect_property Position 'x 1000000'
expect_property PlaybackStatus 's "Playing"'
progress 0:60
progress 999999999:00
progress 1:01
progress 0:003
echo 'audio progress (min:sec): 0:10; remaining: 0:60; track length 1:00' >&3
echo 'audio progress (min:sec): 0:11; remaining: 2:00; track length 1:00' >&3
echo 'audio progress (min:sec): 0:12; remaining: 0:48; track length 1:00x' >&3
echo 'Playback paused' >&3
expect_property PlaybackStatus 's "Paused"'
expect_property Position 'x 1000000'

# Movement resumes immediately, then repeated positions eventually time out.
progress 0:02
expect_property Position 'x 2000000'
expect_property PlaybackStatus 's "Playing"'
progress 0:02
expect_property PlaybackStatus 's "Paused"'

# Returning to the same device via another sender starts a fresh control
# session. Use progress as a barrier after each handoff.
printf 'dacp-id=fixture\nactive-remote=test\n' > "$work/uiplay/uxplay.dacp"
printf '%s\n' '#!/bin/sh' ': > "$HOME/resolving"' 'exec /bin/sleep 10' > "$work/bin/avahi-browse"
chmod +x "$work/bin/avahi-browse"
request_pause() {
    busctl --user call org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player Pause
    for ((i = 0; i < 50; ++i)); do
        [[ -e "$work/resolving" ]] && return 0
        sleep 0.02
    done
    echo 'Expected a fresh pause request' >&2
    return 1
}
echo 'connection request from Phone with deviceID = A' >&3
progress 0:03
expect_property Position 'x 3000000'
request_pause
rm "$work/resolving"
echo 'connection request from Tablet with deviceID = B' >&3
echo 'connection request from Phone with deviceID = A' >&3
progress 0:04
expect_property Position 'x 4000000'
request_pause
expect_property PlaybackStatus 's "Playing"'
busctl --user call org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2 Quit
wait "$app"
app=
TEST
