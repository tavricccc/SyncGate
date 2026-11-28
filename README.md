<p align="center"><img src="res/icon.png" width="96" alt=""></p>

<h1 align="center">SyncGate</h1>

<p align="center">FreeSync only for the apps you choose.</p>

AMD drivers often leave FreeSync (VRR) active for ordinary desktop apps such as browsers, video players and editors. When those apps render slowly, the monitor drops its refresh rate with them and the whole desktop feels sluggish.

SyncGate is a small Windows tray app that keeps FreeSync **off** by default and turns it **on** only while a whitelisted app (your games) is in the foreground on that display. When you quit, it restores each display's original setting.

## Features

- Per-app whitelist; switches on foreground change and when a window moves between monitors
- Per-display control through AMD's official ADLX SDK
- Restores the original FreeSync state on exit or uninstall
- Tray icon shows the current state (green = on, grey = off)
- Per-user installer, no admin rights, optional start at sign-in

## Requirements

- Windows 10/11, AMD Radeon GPU with a current Adrenalin driver
- A FreeSync-capable display

## Build

Requires Visual Studio 2022 (C++ desktop workload) and CMake 3.20+.

```sh
git clone --depth 1 https://github.com/GPUOpen-LibrariesAndSDKs/ADLX adlx
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

`build/Release/SyncGateSetup.exe` is the installer with the app embedded.

`poc/` holds two test tools: `fspoc` toggles FreeSync from the command line, and `vrrgame` is a test window that shows whether VRR is active.

## License

[MIT](LICENSE). FreeSync is a trademark of Advanced Micro Devices, Inc. This project is not affiliated with AMD.
