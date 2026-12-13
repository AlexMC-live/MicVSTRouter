# MicVSTRouter

[Русская версия](README.ru.md)

MicVSTRouter is a Windows app that processes your microphone through a chain of VST3 effects in real time. It sends the processed signal over a virtual cable so Discord, OBS, games, and other apps can use it as a microphone input.

```text
Microphone → MicVSTRouter (VST3 effects) → CABLE Input → CABLE Output → Discord, OBS, or a game
```

- Reorder and bypass effects, and save effect chains as presets.
- Monitor the processed signal in headphones and adjust input and output gain with on-screen meters.
- Bypass the entire chain from any app with **Ctrl+Shift+B**.
- Scan for plugins in a separate process, so a plugin crash during scanning leaves the main app running.
- Use WASAPI Shared or Exclusive. ASIO is available when built with the Steinberg ASIO SDK.

## Download and setup

1. Download the Windows x64 ZIP from [GitHub Releases](https://github.com/AlexMC-live/MicVSTRouter/releases) and extract it. Keep `MicVSTRouter.exe` and `VST3Scanner.exe` together.
2. Install [VB-Cable](https://vb-audio.com/Cable/) and at least one compatible 64-bit VST3 effect.
3. Launch `MicVSTRouter.exe`. In **Настройки** (Settings), select your microphone as the input and **CABLE Input** as the output.
4. Click **Сканировать VST3** (Scan VST3), then **+ Плагин** (Add plugin) to build your chain. For example, add noise reduction, an equalizer, and a compressor in that order.
5. In Discord, OBS, or your game, select **CABLE Output** as the microphone. To hear the processed signal locally, plug in headphones and click **Слушать себя** (Monitor).

If you hear crackling, try WASAPI Shared and a buffer of 256 samples. If the output meter shows clipping, lower the input gain. For monitoring, set your headphones as the Windows default playback device.

## Build from source

Install Git, CMake 3.22 or later, and Visual Studio 2022 or Visual Studio Build Tools with the C++ desktop workload and Windows SDK. On the first build, CMake fetches JUCE 8.0.4.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

Both executables are written to `build/MicVSTRouter_artefacts/Release/`. The optional `build.bat` script can install missing tools via winget and copy the executables into `dist/`.

To enable ASIO, pass `-DASIO_SDK_DIR="C:/SDKs/asiosdk"` to CMake using the path to your SDK.

## Project layout

| Path | Contents |
| --- | --- |
| `src/Audio` | Device selection, audio processing, and monitoring |
| `src/Plugins` | VST3 hosting and effect chains |
| `src/Scanner` | Standalone VST3 scanner |
| `src/Presets` | Presets and application settings |
| `src/UI` | Main window, meters, system tray, and hotkeys |
| `src/Core` | Shared types and data structures |
| `.github/workflows` | Automated Windows build |

## License

MicVSTRouter is licensed under the [GNU Affero General Public License, version 3](LICENSE). See the [JUCE 8.0.4 license and third-party notices](https://github.com/juce-framework/JUCE/blob/8.0.4/LICENSE.md) for framework dependencies. VB-Cable and third-party effects are installed separately.
