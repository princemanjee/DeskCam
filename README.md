# DeskCam

Turn any Windows desktop window or monitor into a webcam that Zoom, Discord, Teams and others can pick. A small tray app, not a studio.

Windows 11 only. What it does and does not do: [docs/spec.md](docs/spec.md). Why it is built this way: [docs/adr](docs/adr).

## Use

1. Start `build\DeskCam.exe`. The first time, it asks to add its camera to Windows (one step, as administrator).
2. Pick a window or a monitor and press **Use this source**.
3. In the call app, choose the camera **DeskCam**. Windows shows it as *DeskCam (Windows Virtual Camera)* in most apps.

Click the tray icon to change the source during a call, stop the camera, set 1280x720 or 1920x1080, or quit.

If a call app was already running and does not list DeskCam, reopen its camera menu or restart it. Some apps read the camera list only once.

## Build

Needs [Bun](https://bun.sh) and Visual Studio 2022 or its Build Tools with the C++ x64 tools and a Windows 11 SDK.

| Command | What it does |
| --- | --- |
| `bun run build` | Builds `build\DeskCam.exe` and `build\deskcam_source.dll`. Keep the two together. |
| `bun run check` | Builds, then runs the tests that need no setup and show nothing on screen. |
| `bun run e2e` | Builds, then drives the real app and reads the real camera. Needs the setup below. Opens a coloured window on the main monitor. |

## Setup and removal

`DeskCam.exe --install` copies `deskcam_source.dll` to `Program Files\DeskCam` and registers it in `HKLM\SOFTWARE\Classes\CLSID`. `DeskCam.exe --uninstall` removes both. If the camera service still holds the old file, Windows deletes it at the next restart.

After a change to the DLL, DeskCam asks for the setup again at start.

## How it works

```
DeskCam.exe (your session)                      deskcam_source.dll (Windows camera service)
window or monitor                               media source, NV12, 30 fps
  > Windows.Graphics.Capture                      > Windows virtual camera
  > GPU: scale, black bars, NV12                      > Zoom, Discord, Teams, Chrome, Camera
  > shared memory  ------------------------------^
```

- `src/core` - frame geometry and the shared memory between the two sides
- `src/source` - the camera DLL
- `src/app` - tray, picker, capture, setup
