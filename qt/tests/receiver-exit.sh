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
while [ "$#" -gt 1 ] && [ "$1" != "-dacp" ]; do shift; done
[ "$1" = "-dacp" ] || exit 1
printf '%s\n' "$2" > "$HOME/credentials-path"
printf 'dacp-id=fixture\nactive-remote=test\n' > "$2"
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
# A second launch must leave the original receiver and its live credentials alone.
receiver=$(cat "$work/pid")
echo 'active-remote=original' > "$work/uiplay/uxplay.dacp"
timeout 5s env -u FLATPAK_ID -u KDE_FULL_SESSION PATH="$work/bin" HOME="$work" \
    XDG_CURRENT_DESKTOP= XDG_CONFIG_HOME="$work" XDG_RUNTIME_DIR="$work" \
    QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$1"
[[ "$(cat "$work/pid")" == "$receiver" ]]
[[ "$(cat "$work/uiplay/uxplay.dacp")" == 'active-remote=original' ]]
expect_property Position 'x 27000000'
credentials=$(cat "$work/credentials-path")
test -s "$credentials"
kill "$(cat "$work/pid")"
rm "$work/pid"
expect_property PlaybackStatus 's "Stopped"'
expect_property Position 'x 0'
expect_property CanPlay 'b false'
test ! -e "$credentials"
test ! -d "$(dirname "$credentials")"
TEST
