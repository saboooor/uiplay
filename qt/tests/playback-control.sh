#!/usr/bin/env bash
# Usage: bash qt/tests/playback-control.sh [path-to-uiplay-qt]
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
cat > "$work/bin/uxplay" <<'RECEIVER'
#!/bin/sh
printf 'dacp-id=fixture\nactive-remote=test\n' > "$HOME/uiplay/uxplay.dacp"
echo 'Title: Test track'
exec /bin/sleep 30
RECEIVER
cat > "$work/bin/avahi-browse" <<'RESOLVER'
#!/bin/sh
: > "$HOME/resolving"
exec /bin/sleep 10
RESOLVER
chmod +x "$work/bin/"{uxplay,avahi-browse}
env -u FLATPAK_ID -u KDE_FULL_SESSION PATH="$work/bin" HOME="$work" \
    XDG_CURRENT_DESKTOP= XDG_CONFIG_HOME="$work" XDG_RUNTIME_DIR="$work" \
    QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$1" &
app=$!

player=(org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player)
status() {
    busctl --user --timeout=1s get-property "${player[@]}" PlaybackStatus
}
for ((i = 0; i < 160; ++i)); do
    [[ "$(status 2>/dev/null || true)" == 's "Playing"' ]] && break
    sleep 0.05
done
[[ "$(status)" == 's "Playing"' ]]

root=(org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2)
[[ "$(busctl --user get-property "${root[@]}" CanRaise)" == 'b true' ]]
[[ "$(busctl --user get-property "${root[@]}" DesktopEntry)" == 's "ca.saboor.uiplay"' ]]
busctl --user --timeout=1s call "${root[@]}" Raise
[[ "$(status)" == 's "Playing"' ]]

# Both the control and a separate property read must complete while the
# resolver is still waiting, before the three-second discovery timeout.
busctl --user --timeout=1s call "${player[@]}" Next
for ((i = 0; i < 50; ++i)); do
    [[ -e "$work/resolving" ]] && break
    sleep 0.02
done
[[ -e "$work/resolving" ]]
[[ "$(status)" == 's "Playing"' ]]
busctl --user --timeout=1s call org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2 Quit
wait "$app"
app=
TEST
