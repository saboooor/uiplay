# UiPlay for Android

This is a native Jetpack Compose client for the [shared receiver](../core/README.md).
It supports 64-bit ARM and x86 Android devices from API 28. The foreground service
owns the receiver, Wi-Fi multicast lock, Android media session and stereo
AudioTrack. Leaving the screen keeps the receiver running. Stop listening
from the screen or the service notification.

## Build

Use a JDK 21 installation and an Android SDK with the command-line tools.
Set `ANDROID_HOME` or point Android Studio at the SDK. Install stable Rust
and ensure Cargo and rustc are on the Gradle process's PATH.

```sh
sdkmanager "platforms;android-37.2" "build-tools;36.0.0" "ndk;29.0.14206865"
rustup target add aarch64-linux-android x86_64-linux-android
cargo install cargo-ndk --version 4.1.2 --locked
cd android
./gradlew :app:assembleDebug
```

Open the `android` directory in Android Studio or install
`app/build/outputs/apk/debug/app-debug.apk` on a test device. On Windows use
`gradlew.bat`. The `buildReceiver` task builds the native library for both
ABIs and generates Kotlin bindings with UniFFI. Outputs stay in the build
directory. No copying of generated Kotlin or shared libraries is required.

## Listen

1. Choose a receiver name and tap **Start receiver** on a trusted local network.
   Allow nearby device access on Android 17 or newer. Notifications are optional.
2. Choose the receiver from a compatible sender on the same network. The network
   must support multicast discovery. Anyone on this network can send audio.
3. Adjust local gain on the player or use Android's system volume. If the sender
   provides playback controls, previous, play/pause and next also work through
   the system media session. Losing audio focus or unplugging headphones stops
   the receiver to avoid unexpected playback.

This target supports classic AirPlay audio. See the core's
[compatibility notes](../core/README.md#network-and-compatibility) and
[third-party notices](../core/README.md#third-party-notices) before
distributing binaries. Release builds are unsigned.

## Verify

Run in the Android directory.

```sh
./gradlew build lint test :app:assembleDebugAndroidTest :app:bundleRelease
```

With a dedicated device or emulator attached, run
`./gradlew :app:connectedDebugAndroidTest`. These tests exercise the packaged
UniFFI library and artwork decoding without advertising a receiver. Also
verify permission denial, background playback, system media controls, Stop
and restart on a test network. Emulator networking can isolate multicast
traffic from the host LAN.
