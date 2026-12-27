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
start_app() {
    env -u FLATPAK_ID -u KDE_FULL_SESSION PATH="$work/bin" HOME="$work" \
        XDG_CURRENT_DESKTOP= XDG_CONFIG_HOME="$work" XDG_RUNTIME_DIR="$work" \
        QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$1" 3>&- &
    app=$!
}
stop_app() {
    busctl --user call org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2 Quit
    wait "$app"
    app=
}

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

start_app "$1"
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
progress 0:03
expect_property Position 'x 3000000'
expect_property PlaybackStatus 's "Playing"'
stop_app

# Shairport Sync sends pause and resume independently of progress. Use a
# real metadata FIFO and exercise both generations of the resume code.
echo '{"Provider":"shairport"}' > "$work/uiplay/settings.json"
printf '%s\n' '#!/bin/sh' 'exec /bin/sleep 30' > "$work/bin/shairport-sync"
chmod +x "$work/bin/shairport-sync"
mkfifo "$work/uiplay/shairport-metadata"
exec 3<> "$work/uiplay/shairport-metadata"
start_app "$1"
echo '<item><type>636f7265</type><code>6d696e6d</code><length>4</length><data encoding="base64">VGVzdA==</data></item>' >&3
expect_property PlaybackStatus 's "Playing"'
for resume in 70726573 7072736d; do # pres, prsm
    echo '<item><type>73736e63</type><code>70617573</code><length>0</length></item>' >&3
    expect_property PlaybackStatus 's "Paused"'
    echo "<item><type>73736e63</type><code>$resume</code><length>0</length></item>" >&3
    expect_property PlaybackStatus 's "Playing"'
done
stop_app
TEST
