# DeskCam

Turn any Windows desktop window or monitor into a webcam for call apps such as Zoom, Discord and Teams. A small tray app, not a studio.

The owner has seen the camera working in a call app, but which one is not recorded. What else was tried: [docs/verification.md](docs/verification.md).

Windows 11. There is also a [Mac app](#mac), which shows the picture in a preview but is not a camera yet. What it does and does not do: [docs/spec.md](docs/spec.md). Why it is built this way: [docs/adr](docs/adr).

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

On Windows (for the Mac, see [below](#mac)). Needs [Bun](https://bun.sh) and Visual Studio 2022 or its Build Tools with the C++ x64 tools and a Windows 11 SDK.

| Command | What it does |
| --- | --- |
| `bun run build` | Builds `build\DeskCam.exe` and `build\deskcam_source.dll`. Keep the two together. |
| `bun run check` | Builds, then runs the tests that need no setup and show nothing on screen. |
| `bun run site:build` | Builds the one-page site from `site/` into `build\site`. |
| `bun run site:publish` | Lists what would go to the `gh-pages` branch and sends nothing. With `--yes` it pushes it. See [docs/pages.md](docs/pages.md). |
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

## Between machines

One DeskCam can send its picture to another DeskCam of the same owner, over Tailscale. The [Mac app sends](#send-to-another-computer). How the two talk, and who may connect, is written down in [docs/protocol.md](docs/protocol.md), with sample messages in `tests/protocol/samples` that the apps are tested against.

## Mac

DeskCam for the Mac (macOS 15.2 or later) shows one window or monitor in a preview, exactly as a call would get it. **It is not a camera yet**: call apps do not list it. What that needs is in [ADR 2](docs/adr/0002-mac-app-without-permissions.md).

1. Start `build/DeskCam.app`. A camera icon appears in the menu bar; there is no Dock icon.
2. Click it, then **Choose window or monitor...**. Press **Share This Window** on a window, or **Share Entire Screen**. The preview opens.
3. The same menu has **Stop** and **Start**, **Hide title bar**, 1280 x 720 or 1920 x 1080, and **Quit DeskCam**.

macOS asks for no permission: your pick is the permission. While DeskCam captures, macOS shows its purple sharing button in the menu bar and on the window.

Good to know:

- **Hide title bar** leaves out the whole bar of ordinary Mac windows, with the toolbar in it (Safari, Finder, Notes). Apps that place their own window buttons, such as Claude and Antigravity, lose only the standard 32 points; the lower 12 to 16 points of their bar stay. A window that has a title bar but no close, minimise and zoom buttons, as some dialogs, keeps its bar.
- A window that is minimised keeps its last picture. So does one that its app only hides when you close it, because macOS does not tell the two apart. When a window is really gone, the picture turns black and the menu says so.
- Sheets and pop-ups of the window are not in the picture.

### Send to another computer

Both computers need [Tailscale](https://tailscale.com), signed in as you, and the other one needs a DeskCam with Receive on.

1. Pick a window or monitor.
2. In the menu, open **Send to** and choose the computer. Only your own Windows PCs and Macs are listed; one that is off is grey.
3. The first time, allow this Mac on the other computer.

While sending is on, the menu bar icon has an arrow, and the menu names the computer, says whether the traffic is direct or relayed (slower), and has **Stop sending**. Sending is off whenever DeskCam starts.

- The other computer sets the size of the picture. The Mac records the screen only while the camera there is in use, or while the preview is open here.
- When the connection is lost, DeskCam tries again until you stop it. When the other computer refuses or is not there, DeskCam switches sending off, and the menu says why.

### Build on the Mac

Needs [Bun](https://bun.sh) and Apple's command line tools (`xcode-select --install`), not Xcode.

| Command | What it does |
| --- | --- |
| `bun run build` | Builds `build/DeskCam.app`. |
| `bun run check` | Builds, and runs the tests that need no permission and show nothing on screen. |
| `bun run e2e` | Builds, then captures small coloured test windows with the real engine and reads every frame, and sends one to a test receiver through the real menu. Takes about 35 seconds. The terminal needs Screen Recording. |
| `bun run try:send` | Builds, then starts the app beside a moving test window and a test receiver that shows what it gets, to try **Send to** by hand without a second computer. |

- `mac/Sources/DeskCamCore` - frame geometry, drawing and the 30 frames a second; who is on the other side (`Tailnet`), H.264 and the connection (`FeedSender`, `FeedLink`). `FrameSink` is where the preview and the sender plug in, and a camera could.
- `mac/Sources/DeskCamApp` - menu, picker, capture, preview
- `mac/Tests/TestReceiver` - the receiving side, for tests. It listens on this Mac only and is not part of the app.
