# DeskCam

Turn a window, a monitor or an installed camera into a webcam for your call apps, on Windows and on Linux. A small tray app, not a studio.

On Windows, the owner has seen the camera working in a call app, but which one is not recorded. What else was tried: [docs/verification.md](docs/verification.md).

There are three apps, and each can send its picture to the others and show theirs:

- **Windows 11:** a camera. It is described first.
- **[Linux](#linux)** (Ubuntu 26.04): a camera too. It has never run on a real Linux computer.
- **[Mac](#mac):** shows the picture in a preview, but is not a camera yet.

What they do and do not do: [docs/spec.md](docs/spec.md) and, for Linux, [docs/linux-spec.md](docs/linux-spec.md). Why it is built this way: [docs/adr](docs/adr).

To rebuild it or fork from a certain feature: [docs/history.md](docs/history.md). Every Task and commit: [docs/breakdown.md](docs/breakdown.md). What is unfinished or untested: [docs/unfinished.md](docs/unfinished.md).

**Download 0.9.0-beta.2,** one file for each:

| Windows 11, x64 | Mac with an M chip, macOS 15.2 or later | Linux: Ubuntu 26.04, x86-64 |
| --- | --- | --- |
| [DeskCam-0.9.0-beta.2-windows-x64.zip](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-windows-x64.zip) | [DeskCam-0.9.0-beta.2-mac-arm64.zip](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-mac-arm64.zip) | [DeskCam-0.9.0-beta.2-linux-x64.deb](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-linux-x64.deb) |

How to install, check and remove it: [Install guide](docs/guides/install.md). What the beta can and cannot do: [release notes](docs/releases/0.9.0-beta.2.md). All versions: [releases page](https://github.com/princemanjee/DeskCam/releases). Licence: [MIT](LICENSE).

## Use on Windows

1. Start `build\DeskCam.exe`. The first time, it asks to add its camera to Windows (one step, as administrator).
2. Pick a monitor, a window or a camera and press **Use this source**.
3. In the call app, choose the camera **DeskCam**. Windows shows it as *DeskCam (Windows Virtual Camera)* in most apps.

Click the tray icon to change the source during a call, stop the camera, set 1280x720 or 1920x1080, or quit.

If a call app was already running and does not list DeskCam, reopen its camera menu or restart it. Some apps read the camera list only once.

### A camera as the source

The cameras of this PC are at the end of the list, as **Camera: ...**. DeskCam's own camera is not among them.

- The camera is on only while it is selected in the open list, while an app reads DeskCam, or while another machine uses the picture. It goes off within 3 seconds after that.
- The picture is shown whole and never mirrored.
- Unplugged, it turns black, and you choose another source. When it gives no picture, DeskCam says so and tries again every 2 seconds. Only one app at a time can use most cameras.

### Hide title bar

The picture of a window leaves out its title bar and frame. The window on the desktop does not change, and monitors are always shown whole. To get the whole window back, turn off **Hide title bar** in the tray menu. DeskCam remembers the choice.

- **Ordinary windows** are cut to their content exactly. A menu bar goes with the title bar.
- **Windows that draw their own title bar** (browsers, chat apps, newer text editors and many other modern apps) are asked which part of them is the title bar, with the question Windows itself asks when you drag a window. Tabs in the title bar go with it.

What DeskCam cannot know:

- Some windows do not say how high their own title bar is. DeskCam then cuts as much as the height of Windows' caption buttons (30 pixels at 100 %), so the lower part of a taller bar stays. Seen with a system tool that runs as administrator and does not answer other programs, and with one other app.
- A window with a normal style but no visible title bar, which also does not say so, loses that same height from its content.
- An app may name a little more than you see. A maximised text editor lost about 8 pixels above its menu.

For less than half a second after a window is maximised, restored or moved to a monitor with another scale, the picture may leave out a few lines of content, so that no strip of title bar is seen.

### Receive from my machines

Shows the picture that another DeskCam of yours sends, over your private network. [Windows PCs](#send-to-another-computer-from-windows), [Macs](#send-to-another-computer) and [Linux computers](#linux) can all send.

1. Turn on **Receive from my machines** in the tray menu. The camera is black until a machine sends. On the other machine, choose this PC under **Send to**.
2. The first time a machine connects, DeskCam asks. Press **Allow**. It does not ask again for that machine; *Allowed machines* in the menu removes it.

- It is **off when DeskCam starts**, always. While it is off, nothing listens.
- Only machines of your own user in the private network get as far as the question. Others are closed without an answer.
- The menu says which machine sends and whether the link is **direct** or **relayed** (slower). It looks 5 seconds after the machine is let in, then once a minute.
- When the link ends, the picture turns black and the menu says why.
- Choosing a source on this PC turns Receive off, unless this PC is sending: the source is then for the other machine. Turning Receive off brings that source back.

### Send to another computer from Windows

Both computers must be in the same private network, signed in as you: **Send to** names the program for it when it is not running. The other one needs a DeskCam with Receive on.

1. Pick a window, monitor or camera.
2. In the tray menu, open **Send to** and choose the computer. Only your own Windows PCs, Macs and Linux computers are listed; one that is offline is grey.
3. The first time, allow this PC on the other computer.

While sending is on, the tray icon is orange with an arrow. The menu names the computer, says whether the link is direct or relayed (slower), and has **Stop sending**.

- It is **off when DeskCam starts**, always.
- The other computer sets the size of the picture. DeskCam captures for it only while the camera there is in use.
- Choosing another source changes the picture there, and the connection stays.
- When the connection is lost, DeskCam tries again until you stop it. When the other computer refuses or is not there, DeskCam switches sending off, and the menu says why.
- A PC can send and receive at the same time. It always sends its own source, never the picture that it receives.

## Build

On Windows (for the others, see [Mac](#build-on-the-mac) and [Linux](#build-and-test-for-linux)). Needs [Bun](https://bun.sh) and the C++ build tools for Windows, version 2022, with the workload for desktop development and a Windows 11 SDK.

| Command | What it does |
| --- | --- |
| `bun run build` | Builds `build\DeskCam.exe` and `build\deskcam_source.dll`. Keep the two together. |
| `bun run check` | Builds, then runs the tests that need no setup and show nothing on screen. Some connect to themselves on 127.0.0.1. Also fails when this file, `docs/` or `site/` names another product; the list is in `scripts/names.test.ts`. |
| `bun run release` | Makes the download for the system it runs on, Windows or Mac (for Linux: `bun run release --linux` on the Mac), from a clean checkout of the current commit, and its SHA-256: `build\release`. Runs the check first. Publishes nothing. See [docs/releasing.md](docs/releasing.md). |
| `bun run site:build` | Builds the product page from `site/` and the guides from `docs/guides/` into `build\site`, and checks their links. |
| `bun run site:serve` | The same, then shows it at <http://localhost:4173/DeskCam/>. |
| `bun run site:publish` | Lists what would go to the `gh-pages` branch and sends nothing. With `--yes` it pushes it. See [docs/pages.md](docs/pages.md). |
| `bun run e2e` | Builds, captures coloured test windows on every monitor, then drives a test copy of the app and reads its real camera. Needs the setup below. A DeskCam in use is not touched: the copy (`DeskCam.exe --test-copy`) has its own camera, *DeskCam test copy*, and its own settings. It also sets up and removes a class and a folder of the copy's own, for which Windows may ask for administrator rights. With *Do not disturb* on, it cannot look at notifications on the screen, and says so. A second run waits for the first. |

### Try receiving without a second machine

`build\deskcam_test_sender.exe` sends a moving test picture: four colours and a black bar that runs from left to right.

1. Start `build\DeskCam.exe --test-copy` and close its picker. It has its own tray icon, and its own camera, *DeskCam test copy*.
2. Run `build\deskcam_test_sender.exe`. It says that nobody listens.
3. Turn on **Receive from my machines** in the menu of the test copy, run the sender again and press **Allow**. Open the camera in any app.
4. Stop the sender with Ctrl+C. The picture turns black, and the menu says why.
5. `deskcam_test_sender --file tests\protocol\samples\to-receiver\bad\<name>.bin` sends a broken message. The connection is closed, and DeskCam stays.

This test copy listens on 127.0.0.1, where no other machine can come, and takes the test sender's word in place of the private network's. The normal DeskCam never does either. From another Windows machine of yours, `deskcam_test_sender --to <its private address>` sends to a normal DeskCam.

### Try sending without a second machine

A second test copy stands for the other machine. It has its own icon, settings and camera, *DeskCam second test copy*.

1. Start `build\DeskCam.exe --test-copy`, close its picker, and turn on **Receive from my machines** in its menu.
2. Start `build\DeskCam.exe --test-copy --second` and pick a window.
3. In the menu of the second one, open **Send to**, choose *test-receiver*, and press **Allow** in the question of the first.
4. Open the camera *DeskCam test copy* in any app. It shows the window that the second copy sends.

The two can send to each other at the same time. Both stay on 127.0.0.1, and the names in **Send to** are made up. The test copy of `bun run try:receive`, below, lists your real machines instead and can send to them.

### Try receiving from a real computer

`bun run try:receive` builds and starts a test copy that uses the real private network and its real identity check. The DeskCam you are using goes on undisturbed.

1. Close the picker of the test copy, and turn on **Receive from my machines** in its menu. The menu says *Waiting for one of your machines*.
2. On the other computer, a Mac, a Linux computer or another PC, pick a window and choose this PC under **Send to**. Press **Allow** on this PC.
3. Open the camera *DeskCam test copy* in any app. The other computer records only while an app uses it.
4. Choose **Stop sending** there. The picture turns black, and the menu here says why.

Only one program on this PC can receive from other machines at a time. If another DeskCam has Receive on, the menu says that the port is in use.

### Measure it

`bun run measure` sends a busy window from one computer to another, and says how many pictures arrive, how old they are, when the picture was black and what it costs. The window shows the clock of the computer that sends as black and white squares, and the two clocks are compared over ssh. It runs on the Windows PC and starts the other half over ssh. The apps are test copies with settings of their own.

| Way | Command on the PC, and what it runs on the other computer |
| --- | --- |
| Mac to PC | `bun run measure --ssh <Mac> --allow --there "cd DeskCam && bun run measure <name of the PC> --width 1280"` |
| PC to Mac | `bun run measure --ssh <Mac> --to <name of the Mac> --width 1280 --there "cd DeskCam && bun run measure --receive-only --allow --seconds 65"` |
| PC to PC | The same with `build\deskcam_meter.exe` on the other PC. ssh has no desktop, so it has to be started on the desktop there, by a scheduled task for example. |

- `<Mac>` is its name for ssh; the names after `measure` and `--to` are those in the private network. Build on both first.
- `--height 1080`, on the side that receives, asks for the larger size. Without `--width 1280` the window is as large as the larger size. `--calm` sends a window in which only the clock moves.
- `--port n`, on both sides, takes another port, when the DeskCam that you use has Receive on.
- `--send <name> --receive` does both at once. `--no-camera` is for a PC where DeskCam was never set up.
- A Mac that sends needs Screen Recording for its terminal, which ssh does not have. Leave out `--there` then, and start its command by hand when the PC says so.
- To try a bad network, the Mac can send through a detour on itself: `--kbits 3000 --wait 40` is slow and late, `--break 10,10` is broken for ten seconds after ten. `--sleep` tells the app that its computer sleeps, on either side; no computer does.

## Setup and removal

`DeskCam.exe --install` copies `deskcam_source.dll` to `Program Files\DeskCam` and registers it in `HKLM\SOFTWARE\Classes\CLSID`. `DeskCam.exe --uninstall` removes both. If the camera service still holds the old file, Windows deletes it at the next restart.

After a change to the DLL, DeskCam asks for the setup again at start.

## How it works

```
DeskCam.exe (your session)                      deskcam_source.dll (Windows camera service)
window, monitor or camera                       media source, NV12, 30 fps
or H.264 from your other machine
  > capture, camera reader or decoder             > Windows virtual camera
  > GPU: scale, black bars, NV12                      > call apps, browsers, Camera
  > shared memory  ------------------------------^
```

- `src/core` - frame geometry, the shared memory between the two sides, the messages between machines. The [Linux app](#linux) uses it too, all but the shared memory and the search for a title bar.
- `src/source` - the camera DLL
- `src/app` - tray, picker, capture, receiver, sender, setup
- `mac` and `linux` - the apps for the Mac and for Linux

## Between machines

One DeskCam can send its picture to another DeskCam of the same owner, over a private network. Every way works between Windows, the Mac and Linux. The Windows app [sends](#send-to-another-computer-from-windows) and [receives](#receive-from-my-machines), and so do the Mac app ([send](#send-to-another-computer), [receive](#receive-from-another-computer)) and the [Linux app](#linux). One computer can do both at once. How the two talk, and who may connect, is written down in [docs/protocol.md](docs/protocol.md), with sample messages in `tests/protocol/samples` that all three apps are tested against.

Linux was shown sending and receiving from a container and a virtual machine only, never as a member of a real private network. The Mac app of 0.9.0-beta.1 gives a smeared picture on Linux: use 0.9.0-beta.2 or later on both.

## Mac

DeskCam for the Mac (macOS 15.2 or later) shows one window, monitor or camera in a preview, exactly as a call would get it. **It is not a camera yet**: call apps do not list it. What that needs is in [ADR 2](docs/adr/0002-mac-app-without-permissions.md).

1. Start `build/DeskCam.app`. A camera icon appears in the menu bar; there is no Dock icon.
2. Click it, then **Choose window or monitor...**. Press **Share This Window** on a window, or **Share Entire Screen**. Or open **Choose camera** and click a camera of this Mac. The preview opens.
3. The same menu has **Stop** and **Start**, **Hide title bar**, 1280 x 720 or 1920 x 1080, **About DeskCam** and **Quit DeskCam**.

For a window or monitor macOS asks for no permission: your pick is the permission. The first time you choose a camera, macOS asks whether DeskCam may use it. While DeskCam captures a window or monitor, macOS shows its purple sharing button in the menu bar and on the window.

Good to know:

- **Hide title bar** leaves out the whole bar of ordinary Mac windows, with the toolbar in it. Apps that place their own window buttons lose only the standard 32 points; the lower 12 to 16 points of their bar stay. A window that has a title bar without the three round buttons, as some dialogs do, keeps its bar.
- A window that is minimised keeps its last picture. So does one that its app only hides when you close it, because macOS does not tell the two apart. When a window is really gone, the picture turns black and the menu says so.
- When the pointer brings out the title bar of a full-screen window, that bar covers the top of the content. It is cut off, except for a strip that is seen for about a tenth of a second while it slides in.
- Sheets and pop-ups of the window are not in the picture.
- A camera is on only while the preview is open and not minimised, or while the other computer uses the picture. It is not mirrored. **It has not been tried with a real camera yet**, only with made-up ones in the tests.

### Send to another computer

Both computers must be in the same private network, signed in as you: **Send to** names the program for it when it is not running. The other one needs a DeskCam with Receive on.

1. Pick a window, monitor or camera.
2. In the menu, open **Send to** and choose the computer. Only your own Windows PCs, Macs and Linux computers are listed; one that is off is grey.
3. The first time, allow this Mac on the other computer.

While sending is on, the menu bar icon has an arrow, and the menu names the computer, says whether the traffic is direct or relayed (slower), and has **Stop sending**. Sending is off whenever DeskCam starts.

- The other computer sets the size of the picture. The Mac records the screen only while the camera there is in use, or while the preview is open here.
- Over a slow connection the picture gets coarser and less smooth, but not much later. When all of it changes at once, the new picture is coarse at first, and it gets sharp in a second or two. The apps of 0.9.0-beta.1, which had none for Linux, may let it stand still for a moment instead, and can be more than a second late when the network gets slow: the correction came after that release.
- When the connection is lost, the other computer keeps the last picture for about 6 seconds, then shows black. DeskCam tries again until you stop it, and the picture comes back by itself. When the other computer refuses or is not there, DeskCam switches sending off, and the menu says why.

### Receive from another computer

1. In the menu, turn on **Receive from my machines**. The preview opens and says that it waits.
2. On the other computer, a Windows PC, a Linux computer or another Mac, choose this Mac under **Send to**.
3. The first time, DeskCam asks. Press **Allow**. *Allowed machines* in the menu removes a computer again.

- It is **off when DeskCam starts**, always. While it is off, nothing listens.
- The picture is in the preview, not in a camera. The other computer records only while the preview is open and not minimised.
- The Mac can send its own source at the same time. It never sends on what it receives.

### Build on the Mac

Needs [Bun](https://bun.sh) and the command line tools of macOS (`xcode-select --install`), not Xcode.

| Command | What it does |
| --- | --- |
| `bun run build` | Builds `build/DeskCam.app`. |
| `bun run check` | Builds, and runs the tests that need no permission and show nothing on screen. |
| `bun run e2e` | Builds, then captures small coloured test windows with the real engine and reads every frame, sends one to a test receiver through the real menu, and tests the Mac's camera with made-up cameras. Then it restarts and opens a test copy of the app, presses macOS's *Stop Sharing*, and puts a test window in full screen for a few seconds. Takes about a minute and a half. The terminal needs Screen Recording and Accessibility. A DeskCam in use is not touched. |
| `bun run try:send` | Builds, then starts the app beside a moving test window and a test receiver that shows what it gets, to try **Send to** by hand without a second computer. Its cameras are made up. |

- `mac/Sources/DeskCamCore` - frame geometry, drawing and the 30 frames a second; who is on the other side, H.264 and the connection (`FeedSender`, `FeedLink`). `FrameSink` is where the preview and the sender plug in, and a camera could.
- `mac/Sources/DeskCamApp` - menu, picker, capture, cameras, preview
- `mac/Tests/TestCameras` - made-up cameras. No test uses a real one, because macOS could count the request as that of your terminal.
- `mac/Tests/TestReceiver` - the receiving side, for tests. It listens on this Mac only and is not part of the app.

## Linux

DeskCam for Linux shows one window, one monitor or one installed camera as a webcam named **DeskCam**, as on Windows. It is for **Ubuntu 26.04** on an x86-64 processor, with GNOME or KDE Plasma (Wayland) or Xfce (X11).

**It has never run on a real Linux computer or with a real camera.** It ran in virtual machines and containers on a Mac, where a picked window was seen in calls in two browsers and a call app. Everything that was not shown: [docs/unfinished.md](docs/unfinished.md).

1. Download [the package](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-linux-x64.deb). To make it yourself: `bun run linux:package` on a Mac that can run Linux containers. It is then in `build/linux`, with another name.
2. In the folder with the package: `sudo apt install ./DeskCam-0.9.0-beta.2-linux-x64.deb`. This also brings Ubuntu's signed camera module. Restart only if the command says so.
3. Start **DeskCam** from the list of apps. Its window opens, with a preview, **Choose window or monitor...** and **Menu**. The tray icon has the same menu.
4. Pick a window, a monitor or a camera, and choose the camera **DeskCam** in the call app. Until you pick something, it is black.

Good to know:

- **Hide title bar works on X11 only.** On Wayland the title bar stays in the picture, and the menu item is grey. An app that draws its own bar keeps it on X11 too.
- **Receive from my machines** shows the picture of another of your computers in the camera, and **Send to** sends this one's. Both are off when DeskCam starts.
- A new resolution waits until no app uses the camera.
- One app at a time can use the camera. An app that takes its cameras from PipeWire may not list DeskCam.
- On a desktop without a tray, everything is in the window, and closing it quits DeskCam.

To remove it: `sudo apt remove deskcam`. The [User Guide](docs/guides/user-guide.md#on-linux) has the rest, and [docs/linux-spec.md](docs/linux-spec.md) says how it is built.

### Build and test for Linux

| Command | Where | What it does |
| --- | --- | --- |
| `bun run linux:check` | Mac | Runs `bun run check` for Linux in a container with a copy of this folder, then removes the container and its image. Needs a program for Linux containers; the script calls it by its command. The first run downloads a Linux base image and a compiler, which stay in the build cache. |
| `bun run linux:e2e` | Mac | Tests in a virtual machine with a Linux kernel of its own. The camera device: 30 pictures a second, a crash, nobody reading. And a desktop without a screen: a real window, picked in the real dialog, is read from the camera while it is resized, covered and closed. Then the app itself is used there, by its tray icon and by its window, with a camera of the kernel's own test driver, on X11 by its own list, receives from the test sender, and sends to a second copy of itself. At the end the package is installed, a picked window is seen in calls in two browsers and a call app, it is used on Plasma, and removed. Then deletes the machine. Needs a program for virtual machines; the script names it when it is missing. No window opens. Takes about ten minutes; the first run also downloads a Linux base image, which is kept. |
| `bun run linux:desktop` | Mac | Installs the package on Ubuntu with an Xfce desktop, in a container of a ready-made image that this Mac must have, and uses DeskCam there with the mouse: the picker, the tray, the window, the resolution. Then removes the container. `--x64` does it for x86-64, slowly. `--measure` sends and receives with this Mac in place of that, a minute for each size and way, and opens test windows. With `--windows` it does so with a Windows computer; the head of [scripts/linux-desktop.ts](scripts/linux-desktop.ts) says how. |
| `bun run linux:package` | Mac | Makes the package for x86-64, `build/linux/deskcam_VERSION_amd64.deb`, in a container, and looks at what is in it. With `--try` it is also installed, used and removed on fresh Ubuntu machines with Secure Boot, one for each kernel. These are made of software, so all four take about an hour; name one after `--try` to try only that. Needs a program for Linux containers. |
| `bun run check` | Linux | Builds `build/deskcam` and its package, and runs the tests that need no camera device, with every sample message. Needs [Bun](https://bun.sh), CMake, Ninja, Git, libyuv, OpenH264, PipeWire, WirePlumber, D-Bus, Qt 6, libxcb, libjpeg, cpio, dpkg-dev, desktop-file-utils, file, Xvfb, Xfwm4 and a C++20 compiler; [this list](linux/Dockerfile) has the names of the packages. The tests use a message bus, a PipeWire and an X server of their own, and nothing appears on the screen. |

To try Receive with one Linux computer: start `build/deskcam --test-copy`, switch on **Receive from my machines**, run `build/deskcam_test_sender` and press **Allow**. The test copy listens on this computer only. Its camera needs a second device: `sudo modprobe v4l2loopback devices=2 exclusive_caps=1,1 card_label='DeskCam,DeskCam test copy'`.

To try Send with one Linux computer: start `build/deskcam --test-copy` and `build/deskcam --test-copy --second`. Switch on **Receive from my machines** in the second, choose **Send to** > **test-receiver** in the first, and press **Allow**. The two are the two computers, and each needs a camera of its own: `sudo modprobe v4l2loopback devices=2 exclusive_caps=1,1 card_label='DeskCam test copy,DeskCam second test copy'`.
