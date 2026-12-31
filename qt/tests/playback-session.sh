#!/usr/bin/env bash
# Usage: bash qt/tests/playback-session.sh [path-to-uiplay-qt]
set -euo pipefail

# Each receiver gets a temporary settings directory, a fake executable and a
# private bus. No real AirPlay device, audio capture, or Discord session.
dbus-run-session -- bash -euo pipefail -s -- "$(realpath "${1:-qt/build/uiplay-qt}")" <<'TEST'
export LC_ALL=C
binary=$1
work=$(mktemp -d)
app=
cleanup() {
    if [[ -n "$app" ]]; then
        kill "$app" 2>/dev/null || true
        wait "$app" 2>/dev/null || true
    fi
    rm -rf "$work"
}
trap cleanup EXIT
player=(org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2.Player)

start() {
    local home=$work/$1
    mkdir -p "$home/bin" "$home/uiplay"
    printf '{"Provider":"%s"}\n' "$1" > "$home/uiplay/settings.json"
    mkfifo "$home/updates"
    exec 3<> "$home/updates"
    if [[ "$1" == uxplay ]]; then
        ln -s "$(command -v stdbuf)" "$home/bin/stdbuf"
        cat > "$home/bin/uxplay" <<'RECEIVER'
#!/bin/sh
while [ "$#" -gt 1 ] && [ "$1" != "-ca" ]; do shift; done
[ "$1" = "-ca" ] || exit 1
printf '%s\n' "$2" > "$HOME/art-path"
exec /bin/cat "$HOME/updates"
RECEIVER
        chmod +x "$home/bin/uxplay"
    else
        cat > "$home/bin/shairport-sync" <<'RECEIVER'
#!/bin/sh
for arg in "$@"; do
    case $arg in
        --metadata-pipename=*) pipe=${arg#*=} ;;
    esac
done
[ -p "$pipe" ] || exit 1
exec /bin/cat "$HOME/updates" > "$pipe"
RECEIVER
        chmod +x "$home/bin/shairport-sync"
    fi
    # Record the lifetime of the visualizer's child without opening any audio device.
    captures=$home/captures
    : > "$captures"
    printf '%s\n' '#!/bin/sh' 'echo $$ >> "$HOME/captures"' 'exec /bin/sleep 60' > "$home/bin/parec"
    chmod +x "$home/bin/parec"
    env -u FLATPAK_ID -u KDE_FULL_SESSION PATH="$home/bin" HOME="$home" \
        XDG_CONFIG_HOME="$home" XDG_RUNTIME_DIR="$home" XDG_CURRENT_DESKTOP= \
        QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software "$binary" 3>&- &
    app=$!
    if [[ "$1" == uxplay ]]; then
        for ((i = 0; i < 100; ++i)); do
            [[ -s "$home/art-path" ]] && break
            sleep 0.05
        done
        art=$(cat "$home/art-path")
    fi
}
stop() {
    busctl --user call org.mpris.MediaPlayer2.UiPlay /org/mpris/MediaPlayer2 org.mpris.MediaPlayer2 Quit
    wait "$app"
    app=
    expect_capture off
    [[ ! -e "$art" && ! -d "$(dirname "$art")" ]]
    exec 3>&-
}
expect_capture() {
    local state pid
    for ((i = 0; i < 100; ++i)); do
        state=off
        while read -r pid; do
            if kill -0 "$pid" 2>/dev/null; then
                [[ $state == off ]] || { echo "Overlapping visualizer captures" >&2; return 1; }
                state=on
            fi
        done < "$captures"
        [[ $state == "$1" ]] && return 0
        sleep 0.05
    done
    echo "Expected visualizer $1, got $state" >&2
    return 1
}
expect() {
    local actual
    for ((i = 0; i < 100; ++i)); do
        actual=$(busctl --user get-property "${player[@]}" "$1" 2>/dev/null || true)
        [[ "$actual" == $2 ]] && return 0
        sleep 0.05
    done
    echo "Expected $1 matching $2, got $actual" >&2
    exit 1
}
reject_metadata() {
    local fields
    fields=$(busctl --user get-property "${player[@]}" Metadata)
    if [[ "$fields" == *"$1"* ]]; then
        echo "Unexpected $1 in $fields" >&2
        exit 1
    fi
}
expect_cleared() {
    expect PlaybackStatus 's "Stopped"'
    expect CanPlay 'b false'
    expect Position 'x 0'
    expect Metadata 'a{sv} 0'
}

start uxplay
expect_cleared
[[ ! -s $captures ]] || { echo "Visualizer launched while idle" >&2; exit 1; }
# The old file can still be present when UxPlay reports a zero-length cover.
cover=$'P3\n1 1\n255\n0 30 255\n'
printf %s "$cover" > "$art"
printf 'Title: Preview\ncoverart size %s\n' "${#cover}" >&3
expect Metadata '*mpris:artUrl*'
expect_capture on
first_capture=$(cat "$captures")
printf 'coverart size 0\nTitle: No cover\n' >&3
expect Metadata '*"No cover"*'
reject_metadata mpris:artUrl
[[ $(cat "$captures") == "$first_capture" ]]
printf 'Playback paused\n' >&3
expect PlaybackStatus 's "Paused"'
expect_capture off
printf 'Playback resumed\n' >&3
expect PlaybackStatus 's "Playing"'
expect_capture on
printf 'Playback paused\nPlayback resumed\n' >&3
printf 'Artist: After quick resume\n' >&3
expect Metadata '*"After quick resume"*'
expect_capture on
printf 'audio progress (min:sec): 0:42; remaining: 0:18; track length 1:00\n' >&3
expect Position 'x 42000000'
# UxPlay can withdraw a title without sending a separate playback-ended line.
printf 'Title: \n' >&3
expect_cleared
expect_capture off
printf 'Title: Replacement\n' >&3
expect Metadata '*"Replacement"*'
expect Position 'x 0'
reject_metadata mpris:length
expect CanSeek 'b false'

cat >&3 <<'EVENTS'
Accepted AirPlay client on socket 1
connection request from First with deviceID = first
Title: Previous track
Artist: Previous artist
Album: Previous album
Genre: Previous genre
audio progress (min:sec): 0:12; remaining: 0:48; track length 1:00
Playback paused
EVENTS
expect PlaybackStatus 's "Paused"'
expect Position 'x 12000000'
expect Metadata '*Previous artist*'
# Empty fields still clear their old values after whitespace trimming.
printf 'Artist: \rAlbum:\nGenre:\nTitle: Updated\n' >&3
expect Metadata '*"Updated"*'
reject_metadata Previous
printf 'Artist: Previous artist\nPlayback ended\n' >&3
expect_cleared

# A second sender may take over before the previous socket has closed.
printf 'Title: Previous track\nArtist: Previous artist\nPlayback paused\n' >&3
expect PlaybackStatus 's "Paused"'
printf 'Accepted AirPlay client on socket 2\nconnection request from Second with deviceID = second\n' >&3
expect_cleared
printf 'Title: New stream\nconnection request from Second with deviceID = second\n' >&3
printf 'Connection closed for socket 1\nAlbum: New album\n' >&3
expect Metadata '*"New album"*'
expect PlaybackStatus 's "Playing"'
expect_capture on
printf 'Connection closed for socket 2\n' >&3
expect_cleared
expect_capture off
stop

hex() { printf %s "$1" | od -An -tx1 | tr -d ' \n'; }
item() {
    local data=${3:-}
    printf '<item><type>%s</type><code>%s</code><length>%s</length><data encoding="base64">%s</data></item>\n' \
        "$(hex "$1")" "$(hex "$2")" "${#data}" "$(printf %s "$data" | base64)" >&3
}
start shairport
expect_cleared
[[ ! -s $captures ]]
item ssnc pbeg
item core minm 'Previous track'
item core asar 'Previous artist'
item ssnc prgr '0/220500/441000'
item ssnc PICT "$cover"
item ssnc paus
expect PlaybackStatus 's "Paused"'
expect_capture off
expect Position 'x 5000000'
expect Metadata '*mpris:artUrl*'
art=$(find "$work/shairport/uiplay" -type f -name albumart.png)
original=$(stat -c %i "$art")
item ssnc PICT "$cover"
item ssnc prsm
expect PlaybackStatus 's "Playing"'
expect_capture on
# No further progress packets arrive. MPRIS must advance from the paused position.
expect Position 'x 6000000'
[[ $(stat -c %i "$art") == "$original" ]]
item ssnc PICT
item core minm 'Without artwork'
expect Metadata '*"Without artwork"*'
reject_metadata mpris:artUrl
item ssnc PICT "$cover"
expect Metadata '*mpris:artUrl*'
item ssnc PICT 'invalid image'
item core minm 'Damaged artwork'
expect Metadata '*"Damaged artwork"*'
reject_metadata mpris:artUrl
cmp "$art" <(printf %s "$cover")
item ssnc PICT "$cover"
expect Metadata '*mpris:artUrl*'
item ssnc pend
expect_cleared
expect_capture off
item ssnc conn '192.0.2.1'
item ssnc pbeg
item ssnc snam 'Office'
item ssnc cdid 'first'
item core minm 'Next track'
expect PlaybackStatus 's "Playing"'
expect Metadata '*"Next track"*'
expect_capture on
# A principal connection can replace the previous sender without a pend.
item ssnc conn '192.0.2.2'
item ssnc snam 'Kitchen'
item ssnc cdid 'second'
expect_cleared
expect_capture off
item core minm 'Replacement'
expect Metadata '*"Replacement"*'
expect_capture on
stop
TEST
