# UiPlay Qt

Native Qt 6 / Qt Quick desktop application for UiPlay.

## Build

```sh
cmake -S qt -B qt/build -DCMAKE_BUILD_TYPE=Release
cmake --build qt/build
./qt/build/uiplay-qt
```

The application expects either `shairport-sync` or `uxplay` to be installed.
The live frequency visualizer uses `parec` from `pulseaudio-utils` to capture
the default output monitor on PulseAudio or PipeWire's PulseAudio compatibility
service. Capture runs only while a receiver is playing a track with a title.
It stops on pause, disconnect or receiver exit. This monitor includes sounds
from other applications. Samples are analyzed locally in memory. Without
`parec`, the visualizer remains idle.
Shairport metadata, album art, receiver lifecycle, settings, device state, logs,
and its D-Bus playback controls are handled by the C++ backend. Window borders,
the title bar, and window controls are supplied by the native window manager.
On KDE Plasma, UiPlay selects KDE's Qt Quick Controls desktop style when it is
installed; elsewhere it follows the active Qt platform style. Settings and the
receiver terminal are native modal dialogs rather than application pages.

For development builds, album-art CDN uploads read `APP_SECRET` from
`qt/.env`. Packaged builds should provide the same value through the
`UIPLAY_APP_SECRET` environment variable. The secret is never written to the
Qt settings file or application logs.

## Playback and sharing

Between Shairport progress reports, the player and MPRIS advance from the
last reported position. Pausing freezes the clock. A new position corrects
it immediately, and a new track starts with a fresh clock. UxPlay still uses
its own progress reports to detect when playback has paused.

Shairport senders can appear in the device list before their IDs arrive.
A named sender without an ID appears only during its session. UiPlay keeps
its artwork local. Artwork uploads wait for a cover image accompanied by
a sender ID. When a sender disconnects or another takes over, UiPlay clears
the previous playback controls, artwork and device ID.

With UxPlay, a probe from another device leaves the current stream playing.
Closing the active connection returns UiPlay to idle, even if you removed
the device from the list. A new connection request lets the next stream
start without inheriting delayed updates from the previous one.

Open **Show devices and settings → Settings**. The three switches are
independent and default to the existing behavior when no value is saved.

- **Animate using desktop audio** controls local monitor capture. Turning
  it off stops `parec` and hides the bars.
- **Show the current track on Discord** shares track details and available
  remote artwork with the local Discord client. Turning it off clears the
  activity and disconnects. If a local Discord listener disconnects, rejects
  the connection or fails to finish its handshake within ten seconds, UiPlay
  tries the next endpoint. It waits ten seconds between full scans.
  The Flatpak sandbox only exposes the host's `discord-ipc-0` socket.
- **Upload new cover art** sends cover images and the sender's device ID
  to UiPlay's CDN when credentials are available, even with Discord off.
  Turning it off cancels outstanding requests and keeps local art available
  to the player and MPRIS. It cannot recall images already sent. Turning it
  back on waits for the next incoming cover.

Changing just these switches keeps the current receiver running. Changing
the receiver name or provider restarts it. If `settings.json` is unreadable
or damaged, all three integrations stay off and UiPlay reports the error
in the receiver terminal. Repair the file before saving.

## Receiver files

UiPlay creates a private `receiver-XXXXXX` directory beside `settings.json`
for each receiver process. This keeps the paths visible to a receiver launched
from Flatpak. The metadata pipe, generated Shairport config, credentials and
local cover are removed when the receiver exits or switches providers.
A forced exit of UiPlay itself can leave a directory behind. Subsequent
runs use a fresh directory and ignore older files in the settings folder.

## Tests

```sh
cmake -S qt -B qt/build -DBUILD_TESTING=ON
cmake --build qt/build
ctest --test-dir qt/build --output-on-failure
```

With Bash, `dbus-run-session`, `busctl` and `stdbuf` installed, CTest also runs
the offscreen receiver tests. They use temporary settings, simulated UxPlay and
Shairport Sync processes, and private D-Bus sessions. The settings tests use
local test sockets, synthetic PCM and simulated upload replies. When available,
CTest uses Qt 6's `qmltestrunner` for layout tests and checks the launcher and
software catalog metadata with `desktop-file-validate` and
`appstreamcli validate --no-net`.

## Native integrations

- MPRIS metadata, progress, playback state, and controls. Desktop clients can
  use [Raise](https://specifications.freedesktop.org/mpris/latest/Media_Player.html)
  to bring the existing UiPlay window forward. This restores a minimized
  player and keeps open settings intact. The window manager decides whether
  to grant the [focus request](https://doc.qt.io/qt-6/qwindow.html#requestActivate).
- Discord Rich Presence with track timestamps and remote artwork.
- Authenticated album-art upload for Discord and MPRIS consumers.
- DACP controls for Shairport Sync and UxPlay, with Shairport D-Bus fallback.
- On supported desktops, open the devices panel and choose **Hide to tray**
  to keep receiving in the background. Click the tray icon to restore the
  window or use its menu for playback controls and **Quit UiPlay**.
  Closing the player window still exits the app.
- AppImage-safe UxPlay environment handling.
- Freedesktop application metadata and icon installation.

## Packages

The release workflow produces four Linux formats for version
`1.0.0-alpha`:

- `UiPlay-1.0.0-alpha-x86_64.AppImage`
- `uiplay-qt_1.0.0~alpha_amd64.deb`
- `UiPlay-1.0.0-alpha-x86_64.flatpak`
- `uiplay-qt-1.0.0_alpha-1-x86_64.pkg.tar.zst`

For a local Arch package, run `bash qt/packaging/build-pacman.sh` as your
regular user. The archive uses root ownership and traversable directories
regardless of your umask. Set `SOURCE_DATE_EPOCH` to a fixed Unix timestamp
to reproduce the package with the same source and toolchain.

Create a `qt-v1.0.0-alpha` tag to publish them together as a GitHub
prerelease. Branch, pull-request, and manually dispatched builds upload the
same files as workflow artifacts without creating a release. Flatpak launches
the host's installed `shairport-sync` or `uxplay` through
`flatpak-spawn --host`; at least one receiver must therefore still be installed
on the host.
