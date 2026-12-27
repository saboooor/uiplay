<img width="128" height="128" alt="image" src="qt/packaging/ca.saboor.uiplay.png" />

# UiPlay

UiPlay is a Qt 6 desktop app for AirPlay audio with Discord Rich Presence and MPRIS integration.

<img height="600" alt="image" src="https://raw.githubusercontent.com/saboooor/uiplay/refs/heads/master/screenshots/app.png" />
<img height="300" alt="image" src="https://raw.githubusercontent.com/saboooor/uiplay/refs/heads/master/screenshots/activity.png" />

## Building the desktop app

Install Qt 6.5 or newer with Qt Quick and Shader Tools, CMake, and a C++20 compiler. Run these commands from the repository root.

```bash
cmake -S qt -B qt/build -DCMAKE_BUILD_TYPE=Release
cmake --build qt/build
./qt/build/uiplay-qt
```

See [`qt/README.md`](qt/README.md) for runtime dependencies and Linux packaging instructions.

## GPUI desktop

Try the [GPUI app](desktop/gpui/README.md) on Linux, Windows or macOS with
Rust and the platform build dependencies. It uses Luminescent's native GPUI
components and the same navigation and player layout as the Qwik frontend.

```bash
cargo run --release --locked --manifest-path desktop/gpui/Cargo.toml
```

## Shared receiver

The [Rust core](core/README.md) embeds a classic AirPlay audio receiver with
UniFFI bindings for Kotlin and a C API for desktop clients. Its documentation
covers supported senders, audio output and local build instructions. The
existing Qt build remains available independently.

## Static Site Generator (Node.js)

Be sure to configure your server to serve very long cache headers for the `build/**/*.js` files.

Typically you'd set the `Cache-Control` header for those files to `public, max-age=31536000, immutable`.

```shell
vp run build
```
