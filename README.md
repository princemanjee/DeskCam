# DeskCam

Turn any Windows desktop window or monitor into a webcam that Zoom, Discord, Teams and others can pick. A small tray app, not a studio.

Windows 11 only. What it does and does not do: [docs/spec.md](docs/spec.md). Why it is built this way: [docs/adr](docs/adr).

## Use

1. Start `build\DeskCam.exe`. The first time, it asks to add its camera to Windows (one step, as administrator).
2. Pick a window or a monitor and press **Use this source**.
3. In the call app, choose the camera **DeskCam**. Windows shows it as *DeskCam (Windows Virtual Camera)* in most apps.

Click the tray icon to change the source during a call, stop the camera, set 1280x720 or 1920x1080, or quit.

If a call app was already running and does not list DeskCam, reopen its camera menu or restart it. Some apps read the camera list only once.

### Hide title bar

The picture of a window leaves out its title bar and frame. The window on the desktop does not change, and monitors are always shown whole. To get the whole window back, turn off **Hide title bar** in the tray menu. DeskCam remembers the choice.

- **Ordinary windows** are cut to their content exactly. A menu bar goes with the title bar.
- **Windows that draw their own title bar** (Chrome, Discord, Notepad, Terminal and most Electron apps) are asked which part of them is the title bar, with the question Windows itself asks when you drag a window. Tabs in the title bar go with it.

What DeskCam cannot know:

- Some windows do not say how high their own title bar is. DeskCam then cuts as much as the height of Windows' caption buttons (30 pixels at 100 %), so the lower part of a taller bar stays. Seen with Task Manager, which runs as administrator and does not answer other programs, and with FleetCommand.
- A window with a normal style but no visible title bar, which also does not say so, loses that same height from its content.
- An app may name a little more than you see. A maximised Notepad loses about 8 pixels above its menu.

For less than half a second after a window is maximised, restored or moved to a monitor with another scale, the picture may leave out a few lines of content, so that no strip of title bar is seen.

## Build

Needs [Bun](https://bun.sh) and Visual Studio 2022 or its Build Tools with the C++ x64 tools and a Windows 11 SDK.

| Command | What it does |
| --- | --- |
| `bun run build` | Builds `build\DeskCam.exe` and `build\deskcam_source.dll`. Keep the two together. |
| `bun run check` | Builds, then runs the tests that need no setup and show nothing on screen. |
| `bun run pages:build` | Builds the one-page site from `site/` into `build\site`. |
| `bun run pages:publish` | Lists what would go to the `gh-pages` branch and sends nothing. With `--yes` it pushes it. See [docs/pages.md](docs/pages.md). |
| `bun run e2e` | Builds, captures coloured test windows on every monitor, then drives a test copy of the app and reads its real camera. Needs the setup below. A DeskCam in use is not touched: the copy (`DeskCam.exe --test-copy`) has its own camera, *DeskCam test copy*, and its own settings. |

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
