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
cat > "$work/bin/uxplay" <<'RECEIVER'
#!/bin/sh
echo $$ > "$HOME/pid"
printf 'dacp-id=fixture\nactive-remote=test\n' > "$HOME/uiplay/uxplay.dacp"
echo 'Title: Test track'
echo 'audio progress (min:sec): 0:27; remaining: 0:33; track length 1:00'
exec /bin/sleep 30
RECEIVER
chmod +x "$work/bin/uxplay"

env -u FLATPAK_ID -u KDE_FULL_SESSION PATH="$work/bin" HOME="$work" \
    XDG_CURRENT_DESKTOP= XDG_CONFIG_HOME="$work" XDG_RUNTIME_DIR="$work" \
    QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$1" &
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
kill "$(cat "$work/pid")"
rm "$work/pid"
expect_property PlaybackStatus 's "Stopped"'
expect_property Position 'x 0'
expect_property CanPlay 'b false'
test ! -e "$work/uiplay/uxplay.dacp"
busctl --user call org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2 Quit
wait "$app"
app=

# Shairport may send just one progress sample (4s into 10s here). The
# position should advance on its own, but never outlive the receiver.
echo '{"Provider":"shairport"}' > "$work/uiplay/settings.json"
cat > "$work/bin/shairport-sync" <<'RECEIVER'
#!/bin/sh
echo $$ > "$HOME/pid"
{
    echo '<item><type>636f7265</type><code>6d696e6d</code><length>4</length><data encoding="base64">VGVzdA==</data></item>'
    echo '<item><type>73736e63</type><code>70726772</code><length>15</length><data encoding="base64">MC8xNzY0MDAvNDQxMDAw</data></item>'
} > "$HOME/uiplay/shairport-metadata"
exec /bin/sleep 30
RECEIVER
chmod +x "$work/bin/shairport-sync"
env -u FLATPAK_ID -u KDE_FULL_SESSION PATH="$work/bin" HOME="$work" \
    XDG_CURRENT_DESKTOP= XDG_CONFIG_HOME="$work" XDG_RUNTIME_DIR="$work" \
    QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$1" &
app=$!
expect_property PlaybackStatus 's "Playing"'
expect_property Position 'x 5000000'
kill "$(cat "$work/pid")"
rm "$work/pid"
expect_property PlaybackStatus 's "Stopped"'
sleep 1.1
expect_property Position 'x 0'
TEST
