# UiPlay for GPUI

A native desktop frontend for the [shared receiver](../../core/README.md).
It uses [@luminescent/ui-gpui](https://github.com/LuminescentDev/ui/tree/bbb9e7e7601bc8237eafda6942d22d0149284445/packages/ui-gpui)
for navigation, buttons, tabs, form fields, menus, color selection and volume.
The layout follows the original [Qwik player](../../src/routes/index.tsx)
and [navigation](../../src/components/Nav.tsx). Window controls use the desktop's
native decorations.

## Run

Use stable Rust. Install the platform build tools for your system.

- Linux requires the ALSA, Fontconfig, Wayland, xkbcommon, X11/XCB and OpenSSL
  development packages. On Ubuntu, run
  `sudo apt install build-essential pkg-config libasound2-dev libfontconfig1-dev libxkbcommon-x11-dev libwayland-dev libx11-xcb-dev libssl-dev`.
- Windows requires the MSVC Rust toolchain, Visual Studio C++ build tools
  and Windows SDK.
- macOS requires Xcode and the Metal toolchain.

From the repository root, run

```sh
cargo run --release --locked --manifest-path desktop/gpui/Cargo.toml
```

UiPlay starts offline. Open **Settings** to change the receiver name and
artwork preference. Select
**Start receiver** on a trusted network, then choose the name on the sending
device. Anyone on that network can send audio. This is classic AirPlay audio,
without a password. See the [compatibility notes](../../core/README.md#network-and-compatibility).

Audio goes to the system's default output. The volume slider changes only
this app's gain. Transport controls require support from the sender. Stop
listening with **Stop** or close the window. The settings and randomly
generated receiver ID are stored in `receiver.json` in the platform's
UiPlay GPUI configuration directory, separately from the Qt app.

## Appearance

Open **Settings → Appearance** to preview the background. **Album artwork**
uses the current cover color and falls back to UiPlay purple when artwork
is unavailable or hidden. **Custom color** lets you drag on the color field,
pick a swatch or type an RGB value such as `#1AC6AE` or `#08F`. **Off** removes
the tint. Strength ranges from 0 to 100 and defaults to 70, which preserves
the original background.

**Save** applies changes from both settings tabs. Enter in the receiver name
field also saves. **Cancel** or Escape discards the preview. With a menu
open, Escape closes the menu first.

## Verify

The GPUI app has its own Cargo workspace and lockfile to keep desktop
dependencies out of mobile builds. Run in this directory.

```sh
cargo fmt --all -- --check
cargo clippy --locked --all-targets -- -D warnings
cargo test --locked
cargo build --release --locked
```

## Third-party notices

This target depends on [Luminescent UI](https://github.com/LuminescentDev/ui/blob/bbb9e7e7601bc8237eafda6942d22d0149284445/LICENSE)
(AGPLv3) and embeds [Lucide icons](icons/LICENSE). Before distributing binaries,
review these licenses and the [core notices](../../core/README.md#third-party-notices).
