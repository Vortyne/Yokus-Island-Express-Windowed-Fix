# Yoku's Island Express Windowed Fix

Play Yoku's Island Express (PC, Steam) in borderless or windowed mode on a monitor running at more than 60 Hz.

### [Download Here](https://github.com/Vortyne/Yokus-Island-Express-Windowed-Fix/releases/tag/latest)

Out of the box, the game only offers windowed and borderless modes when your desktop is set to 60 Hz. On a 120 Hz or 144 Hz monitor it says:

> Desktop resolution need to be set to 60Hz for Windowed mode to be available

and it switches to exclusive fullscreen as soon as you click its window. This fix removes that limit without changing your monitor's refresh rate, and keeps the game at its normal speed.

## Install

1. Build `XINPUT9_1_0.dll` (see [Build](#build) below), or download it from [Releases](../../releases) if one is published.
2. Put it in the game folder, next to `Yoku.exe`. For Steam that's usually
   `C:\Program Files (x86)\Steam\steamapps\common\Yokus Island Express`.
3. Start the game from Steam as usual. The default video mode (`auto`) now gives you borderless fullscreen. To get a normal window with a title bar, choose Windowed in the game's options.

## Uninstall

Delete `XINPUT9_1_0.dll` (and `yoku-windowed.log`) from the game folder.

## Why the game wants 60 Hz

The game moves forward one step per frame it draws instead of by elapsed time, so it only plays at the right speed at 60 fps. In exclusive fullscreen it switches your monitor to 60 Hz itself. A window can't change the monitor's refresh rate, and on a 120 Hz desktop the game would run at double speed. So the developers allowed windowed modes only on a desktop that's already at 60 Hz.

## How the fix works

The game loads `XINPUT9_1_0.dll` (the controller library) from its own folder before the one in Windows. This DLL takes its place and:

1. **Reports 60 Hz** when the game asks Windows for the refresh rate (`EnumDisplaySettingsW`, and `GetDeviceCaps` with `VREFRESH`), so windowed and borderless modes are allowed.
2. **Keeps the game at 60 fps** by changing how it presents frames. On a 120 Hz desktop each frame waits for two screen refreshes (sync interval 2), and on 180 Hz or 240 Hz it waits for three or four. With vsync off, or at a refresh rate that isn't a multiple of 60 (144 Hz, for example), a timer spaces frames 1/60 s apart.
3. **Passes controller input through** to the real `XInput9_1_0.dll` in System32, so controllers still work.

The game's files aren't modified. Everything happens in memory while the game runs. Uninstalling the DLL brings back the original behavior.

## Log

Every launch writes `yoku-windowed.log` beside the DLL. It shows what was intercepted and the measured frame rate every 5 seconds. A typical log on a 120 Hz desktop:

```
desktop 120 Hz; hooks: EnumDisplaySettingsW=1 GetDeviceCaps=1 D3D11CreateDevice=1
EnumDisplaySettingsW(mode=-1) 1920x1080 @ 120 Hz -> 60 Hz
D3D11 device created, factory hooked
CreateSwapChain windowed=1 1536x864
swap chain hooked
fps 59.9 (desktop 120 Hz, sync interval 2)
fps 60.0 (desktop 120 Hz, sync interval 2)
```

## Build

You need Visual Studio 2019 or newer, or its Build Tools, with the **Desktop development with C++** workload. Then run:

```
build.bat
```

The DLL is written to `build\XINPUT9_1_0.dll`. It's a 64-bit DLL with the C runtime built in, so it needs no extra redistributables.

## Tested with

- Steam version of Yoku's Island Express, Windows 10, NVIDIA GPU, 1920×1080 at 120 Hz.

On a 60 Hz desktop the DLL changes nothing about frame pacing. It still answers 60 Hz, which is what the game would have read anyway.

## License

GPL-3.0. See [LICENSE](LICENSE).
