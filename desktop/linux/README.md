# Linux Qt receiver

Build the [Qt app](../../qt/README.md) with the [shared Rust receiver](../../core/README.md)
as an additional provider. The default Qt build keeps its existing dependencies
and support for Shairport Sync and UxPlay.

Install stable Rust and Qt Multimedia in addition to the normal Qt build tools.
Run these commands from the repository root.

```sh
cmake -S qt -B qt/build -DCMAKE_BUILD_TYPE=Release -DUIPLAY_SHARED_RECEIVER=ON -DBUILD_TESTING=ON
cmake --build qt/build
ctest --test-dir qt/build --output-on-failure
./qt/build/uiplay-qt
```

1. Open the devices panel and select **Settings**.
2. Choose **Built-in (classic AirPlay)**, give the receiver a name and
   select **Save and restart receiver**. Only use this option on a trusted
   local network. Anyone on the network can send audio without a password.
3. Select the receiver on the sending device. Audio goes to the default output
   at 44.1 kHz in stereo. The sender must support DACP for transport controls.
4. Select **Stop receiver** or quit to stop listening. On subsequent launches,
   select **Start receiver** to listen again.

The Qt app keeps the random receiver ID in `uiplay/receiver.ini` under the
user configuration directory. The built-in provider exposes cover art to
MPRIS using a temporary local file and does not upload it. The existing
Discord integration can still show track information. See the
[compatibility and license notes](../../core/README.md#network-and-compatibility)
before distributing this build.

Set `-DUIPLAY_SHARED_RECEIVER=OFF` to return to an external-only build.
If the saved provider is unavailable, select a new one in Settings.
