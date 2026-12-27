# UiPlay for GPUI

A native desktop frontend for the [shared receiver](../../core/README.md).
It uses [@luminescent/ui-gpui](https://github.com/LuminescentDev/ui/tree/32d048fdffb5360e0f4efe7b819fe4c0bb15f413/packages/ui-gpui)
for the navigation, buttons, settings card, text field, switch and volume
slider. The layout follows the original [Qwik player](../../src/routes/index.tsx)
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

UiPlay starts offline. Choose **Settings** to set the receiver name and
artwork preference. Enter saves changes and Escape discards them. Select
**Start receiver** on a trusted network, then choose the name on the sending
device. Anyone on that network can send audio. This is classic AirPlay audio,
without a password. See the [compatibility notes](../../core/README.md#network-and-compatibility).

Audio goes to the system's default output. The volume slider changes only
this app's gain. Transport controls require support from the sender. Stop
listening with **Stop** or close the window. The settings and randomly
generated receiver ID are stored in `receiver.json` in the platform's
UiPlay GPUI configuration directory, separately from the Qt app.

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

This target depends on [Luminescent UI](https://github.com/LuminescentDev/ui/blob/32d048fdffb5360e0f4efe7b819fe4c0bb15f413/LICENSE)
(AGPLv3) and embeds [Lucide icons](icons/LICENSE). Before distributing binaries,
review these licenses and the [core notices](../../core/README.md#third-party-notices).
