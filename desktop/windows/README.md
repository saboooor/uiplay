# UiPlay for Windows

The native Windows 11 app uses WinUI 3, the [shared receiver's C ABI](../../core/include/uiplay.h)
and WASAPI. It supports x64 and ARM64. Windows volume and UiPlay's local gain
are independent. System media controls appear for an active sender. Playback
commands require sender support.

## Build and run

Install the .NET 11 SDK, stable Rust and Visual Studio C++ build tools with
a Windows SDK. For ARM64, include the matching MSVC tools. From this directory
in PowerShell, run

```powershell
rustup target add x86_64-pc-windows-msvc
dotnet publish UiPlay.Desktop.csproj -c Release -r win-x64 --self-contained true -o bin/portable-x64
./bin/portable-x64/UiPlay.Desktop.exe
```

For ARM64 use `aarch64-pc-windows-msvc`, `win-arm64` and a separate output
directory. The project builds the Rust library from the locked workspace and
copies it into the app folder. Keep all files in that folder together.

1. Enter a receiver name and select **Start receiver** on a trusted network.
   If Windows prompts for firewall access, allow the app only on the intended
   private network. Anyone on that network can send audio.
2. Select the receiver in AirPlay on a compatible device. Playback follows the
   Windows default sound output. Previous, play/pause and next are available
   when the sender supports remote commands.
3. Select **Stop receiver** or close the app to release the listener. Settings
   and the randomly generated receiver ID stay in `%LOCALAPPDATA%/UiPlay/receiver.json`.

See [compatibility](../../core/README.md#network-and-compatibility) and
[third-party notices](../../core/README.md#third-party-notices) before
distributing builds. The Windows audio libraries are provided by
[NAudio](https://github.com/naudio/NAudio) under the MIT license.

## Verify

After publishing for your machine, put that folder on PATH so the test host
loads the same receiver DLL as the app.

```powershell
$env:PATH = "$(Resolve-Path bin/portable-x64);$env:PATH"
dotnet test tests/UiPlay.Tests.csproj -c Release
dotnet format UiPlay.Desktop.csproj --verify-no-changes
dotnet format tests/UiPlay.Tests.csproj --verify-no-changes
```

The tests cover the C interface, stereo buffer boundaries and preference
recovery without opening a network listener. The CI smoke test opens and
closes the published x64 application while it is stopped.
