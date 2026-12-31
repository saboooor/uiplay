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
service. Without `parec`, the visualizer remains idle.
Shairport metadata, album art, receiver lifecycle, settings, device state, logs,
and its D-Bus playback controls are handled by the C++ backend. Window borders,
the title bar, and window controls are supplied by the native window manager.
On KDE Plasma, UiPlay selects KDE's Qt Quick Controls desktop style when it is
installed; elsewhere it follows the active Qt platform style. Settings and the
receiver terminal are native modal dialogs rather than application pages.

To keep listening activity and artwork local, uncheck **Share listening
activity on Discord and upload cover art** in Settings, then save. This
disconnects Discord and stops cover uploads. The receiver, local artwork
and MPRIS remain available. Sharing defaults to on for compatibility.
Disabling it does not remove previously uploaded covers.

For development builds, album-art CDN uploads read `APP_SECRET` from
`qt/.env`. Packaged builds should provide the same value through the
`UIPLAY_APP_SECRET` environment variable. The secret is never written to the
Qt settings file or application logs.

## Native integrations

- MPRIS metadata, progress, playback state, and controls.
- Discord Rich Presence with track timestamps and remote artwork.
- Authenticated album-art upload for Discord and MPRIS consumers.
- DACP controls for Shairport Sync and UxPlay, with Shairport D-Bus fallback.
- AppImage-safe UxPlay environment handling.
- Freedesktop application metadata and icon installation.

## Packages

The release workflow produces four Linux formats for version
`1.0.0-alpha`:

- `UiPlay-1.0.0-alpha-x86_64.AppImage`
- `uiplay-qt_1.0.0~alpha_amd64.deb`
- `UiPlay-1.0.0-alpha-x86_64.flatpak`
- `uiplay-qt-1.0.0_alpha-1-x86_64.pkg.tar.zst`

Create a `qt-v1.0.0-alpha` tag to publish them together as a GitHub
prerelease. Branch, pull-request, and manually dispatched builds upload the
same files as workflow artifacts without creating a release. Flatpak launches
the host's installed `shairport-sync` or `uxplay` through
`flatpak-spawn --host`; at least one receiver must therefore still be installed
on the host.
