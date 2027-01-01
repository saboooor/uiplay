# Shared UiPlay receiver

This crate runs a classic AirPlay audio receiver in the app process. The same
receiver can be used directly from Rust, through generated Kotlin bindings from
UniFFI, or through the [desktop C API](include/uiplay.h). All three paths use
the same receiver lifecycle, track metadata, sender controls and PCM buffer.
The platform app owns audio output, media integration and user preferences.

## Contract

1. Create a receiver and wait for an explicit user action to start listening.
   Pass the display name and an empty device ID. Save the returned snapshot's
   `device_id` locally and pass it on later starts. The ID is randomly generated,
   independent of the hardware MAC address.
2. Run start, stop and transport commands on a worker thread. Poll the small
   snapshot for playback changes. Fetch artwork only when `artwork_revision`
   changes. Zero indicates no artwork. The receiver limits images to 4 MiB
   and 3072 pixels on each axis. Treat the encoded image as untrusted input.
3. Pull up to 4096 frames at a time from a single consumer. PCM is signed 16-bit
   stereo, little endian, 44,100 frames per second. Apply no additional sender
   volume scaling. Supply silence or wait on a short read. Flush any native
   audio queue when `audio_revision` changes. The receiver keeps at most
   250 ms of sound, dropping the oldest frames when the output stalls.
4. Offer previous, play/pause and next only when `can_control` is true. A sender
   must provide DACP details and accept the commands. Playback changes follow
   received audio. Stop and release the receiver when finished.

### Network and compatibility

Start opens a listener on available interfaces and advertises `_raop._tcp`
with multicast DNS. Use only on trusted networks. The receiver accepts one
client, with no password, and advertises PCM and ALAC with plain and RSA
transport. It supports 44.1 kHz mono and stereo audio. Support varies by
sender. AirPlay 2, screen mirroring and DRM playback are out of scope.
The receiver library suppresses multicast discovery when `CI` is set.
The loopback test uses this behavior and a loopback-only ephemeral port.

## Build and verify

Run from the repository root using stable Rust with Clippy and rustfmt.

```sh
cargo fmt --all -- --check
cargo clippy --workspace --all-targets --all-features --locked -- -D warnings
cargo test --locked --workspace
cargo build --locked --release --lib
```

On Linux, exercise the native interface and generate Kotlin bindings like this.

```sh
cc -std=c11 -Wall -Wextra -Werror -Icore/include core/tests/desktop.c -Ltarget/release -luiplay_core -o target/desktop-test
LD_LIBRARY_PATH=target/release target/desktop-test
cargo run --locked --features bindgen-cli --bin uniffi-bindgen -- generate --library target/release/libuiplay_core.so --language kotlin --out-dir target/bindings --no-format
```

### Third-party notices

The receiver uses [shairplay 0.13](https://crates.io/crates/shairplay/0.13.0)
with default features disabled. The crate declares LGPL-3.0-or-later and
includes a GPL-3.0-only header in `src/raop/config.rs` (© 2026 Fabian Schmieder).
See the [LGPL](licenses/LGPL-3.0.txt) and [GPL](licenses/GPL-3.0.txt) texts.
Review this discrepancy and the licensing of the complete dependency tree
before distributing binaries. The dependency versions and source checksums
are pinned in [Cargo.lock](../Cargo.lock). Use `cargo vendor --locked` to
obtain the corresponding dependency sources.
