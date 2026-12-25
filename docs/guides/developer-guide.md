# Developer Guide

[Quick Start](quick-start.md) | [Install](install.md) | [User Guide](user-guide.md) | **Developer Guide**

![Artwork: two angle brackets of frosted glass around an orange and a teal disc.](../../site/img/guide-developer-guide.webp)

How to build DeskCam, test it, find your way in the code, and fork it.

- [Build](#build)
- [Test](#test)
- [Run a test copy](#run-a-test-copy)
- [How the code is laid out](#how-the-code-is-laid-out)
- [The feed protocol](#the-feed-protocol)
- [Fork from a feature](#fork-from-a-feature)

DeskCam is three apps in one repository, for Windows, the Mac and Linux. Each sends its picture to the others and receives theirs, by one [protocol](#the-feed-protocol), and all are tested against the same sample messages.

- **Windows:** C++. It is a camera.
- **Linux:** C++ with Qt. It is a camera too, and shares `src/core` with the Windows app. There is no download of it yet.
- **Mac:** Swift, and no code in common with the other two. It **is not a camera**: call apps do not list it, and it shows the picture it receives in a preview.

## Build

| | Windows 11 | Mac | Linux |
| --- | --- | --- | --- |
| Needs | [Git](https://git-scm.com), [Bun](https://bun.sh), and the [C++ build tools for Windows](https://visualstudio.microsoft.com/downloads/), version 2022, with the x64 tools and a Windows 11 SDK | [Bun](https://bun.sh) and Apple's command line tools (`xcode-select --install`). The full Xcode is not needed. | Ubuntu 26.04, [Bun](https://bun.sh), and the packages in [this list](../../linux/Dockerfile) |
| Makes, in `build` | `DeskCam.exe` and `deskcam_source.dll` | `DeskCam.app` | `deskcam`. `bun run check` also makes the package, a `.deb` file. |

The commands are the same on Windows, the Mac and Linux. No packages of Bun are needed:

```sh
git clone https://github.com/princemanjee/DeskCam.git
cd DeskCam
bun run build
```

**On Windows,** keep the two files together. The first start asks once for administrator rights, to register the DLL: see [the one administrator step](install.md#the-one-administrator-step). The same source gives the same DLL, byte for byte, so a rebuild does not ask again unless you change the DLL.

**On the Mac,** the build makes an app for the kind of processor it runs on, with an ad hoc signature. An app that you built yourself is not a download, so you do not have to allow it first.

**For Linux,** you need no Linux computer. On a Mac that can run Linux containers, `bun run linux:package` makes the package for x86-64 in a container: see the [Install guide](install.md#linux).

## Test

| Command | What it does | Needs |
| --- | --- | --- |
| `bun run check` | Builds, then runs the tests that need no setup and show nothing on screen | Nothing more |
| `bun run e2e` | Builds, then drives the real app and reads the pictures it makes. Coloured windows open and close by themselves; on the Mac one of them fills the monitor for a few seconds. | Windows: the setup, done once. Mac: Screen Recording and Accessibility for your terminal. |

No test opens a real camera. On Windows they use a virtual camera of the project's own, on the Mac made-up ones. If you change how a camera is opened or read, try it with a real one too.

Run `check` before each commit. Run `e2e` too when you change capture, the camera, a menu or the connection.

There is no `e2e` on Linux itself. The Linux app is tested from a Mac, and each of these removes its container or virtual machine at the end:

| Command | What it does | Needs |
| --- | --- | --- |
| `bun run linux:check` | Runs `check` for Linux in a container. Run it when you change `src/core` or `linux`. | A program for Linux containers |
| `bun run linux:e2e` | Uses the app and its camera on GNOME and Plasma in a virtual machine, also in calls. Run it when you change `linux/src`. | A program for virtual machines. The script names it when it is missing. |
| `bun run linux:desktop` | Installs the package on an Xfce desktop in a container and uses it with the mouse. With `--measure` it sends to and receives from this Mac. | A program for Linux containers, and a ready-made Ubuntu image: see the head of [the script](../../scripts/linux-desktop.ts) |
| `bun run linux:package --try` | Installs the package on x86-64 computers made of software, with Secure Boot | A program for Linux containers, and about an hour |

For work on the connection between machines:

| Command | Where | What it does |
| --- | --- | --- |
| `bun run try:send` | Mac | Starts the app beside a moving test window and a test receiver, to try **Send to** without a second computer |
| `bun run try:receive` | Windows, Mac | Starts a test copy that receives from your real machines over the private network. On the Mac it has its own settings too. |
| `bun run measure` | Windows, Mac | Measures the delay, the pictures a second and the cost, from any computer to any other. For Linux it is `bun run linux:desktop --measure`. The steps are in the [README](../../README.md#measure-it). |
| `bun run slow` | Windows, Mac, Linux | Runs only the test of the sender on a way that gets slow: 16 Mbit/s, then 4 for ten seconds, then 16 again, at 1920x1080. It prints a line for every second and fails if a picture is half a second late. `bun run check` runs it too, but not on Windows, where the sender still fails it. On a Mac, `bun run linux:check --slow` runs the one for Linux in a container. On Linux itself it needs root with the right to shape the network (NET_ADMIN) and the `tc` command; without them `bun run check` says that it was not run. |

What was shown to work, and how, is in [verification.md](../verification.md) and the files that it lists. If you change something that they describe, test it again.

To add your results, make a new file, `docs/verification/<task id>.md`. Begin it with one heading: `# What was tried: Try it results, YYYY-MM-DD`. A link from there to another page of `docs/` begins with `../`. Do not add to `verification.md` or to the file of another Task: two people who add to the same place get a merge conflict. If your results replace older ones, say so in your file. `bun run check` fails if `verification.md` gets a result of its own, or if a link in the results leads to no file.

## Run a test copy

On Windows you can run your build beside the DeskCam you use every day:

```powershell
.\build\DeskCam.exe --test-copy
```

The test copy has its own icon, its own settings and its own camera, named **DeskCam test copy**. Both use the same installed DLL. If you changed the DLL, the setup replaces it for both.

To see it receive without a second computer:

1. Close the window for choosing a source, and turn on **Receive from my machines** in the menu of the test copy.
2. Run `.\build\deskcam_test_sender.exe` and press **Allow**.
3. Open the camera **DeskCam test copy** in any app. You see four colours and a black bar that runs from left to right.
4. Press Ctrl+C in the terminal. The picture turns black.

This test copy listens only on `127.0.0.1` and takes the word of the test sender in place of the private network's. The normal DeskCam does neither.

To see it send, start a second test copy beside it with `.\build\DeskCam.exe --test-copy --second`, choose a source there, and choose *test-receiver* under **Send to**. Each of the two can send to the other.

Linux has the same two test copies, `build/deskcam --test-copy` and `--test-copy --second`. Each needs a camera device of its own: see the [README](../../README.md#build-and-test-for-linux).

## How the code is laid out

![The way of the picture on Windows. DeskCam.exe, in your session, captures a window or monitor, reads a camera of this PC, or decodes H.264 pictures from another computer. It scales them, adds black bars, makes NV12 and puts the newest picture in shared memory. deskcam_source.dll, in the Windows camera service, hands it out 30 times a second to the Windows virtual camera, which call apps open.](../../site/img/diagrams/code.svg)

The DLL only hands out pictures. It captures nothing and knows nothing about the network, so most changes are made in the app alone and need no new administrator step.

| Folder | What is in it |
| --- | --- |
| `src/app` | The Windows app: tray menu (`main.cpp`), choosing a source (`picker.cpp`), capture, the cameras of this PC (`camera.cpp`, `cameras.cpp`), title bar, receiver and decoder, sender (`feed_sender.cpp`) and encoder, setup |
| `src/core` | Code without a user interface, for Windows and Linux: geometry, cropping, the protocol reader, the identity check, the words of About. Not used on Linux: the shared memory (`frame_channel.cpp`) and the search for a title bar (`title_strip.cpp`) |
| `src/source` | The camera DLL |
| `mac/Sources/DeskCamApp` | The Mac app: menu, Apple's picker, capture, the cameras of this Mac (`CameraMenu.swift`, `CameraCapture.swift`, `SystemCameras.swift`), preview |
| `mac/Sources/DeskCamCore` | Mac code without a user interface: drawing, the 30 pictures a second, encoder, decoder, sender, receiver, the private network |
| `linux` | The Linux app: tray, menu and window (`src/menu.cpp`), who needs the picture (`src/engine.cpp`), the picture (`src/composer.cpp`), the camera device (`src/loopback.cpp`), windows on Wayland (`src/portal.cpp`) and X11 (`src/x11_capture.cpp`), its package, tests and build. [Its spec](../linux-spec.md) names every file, and [ADR 8](../adr/0008-linux-app.md) has the reasons. |
| `tests` | Tests of the Windows app and `src/core`, and the protocol samples in `tests/protocol/samples` |
| `mac/Tests` | Mac tests, made-up cameras, the test receiver and the end-to-end run |
| `scripts` | Build, measuring and the site |
| `docs` | [Spec](../spec.md), [protocol](../protocol.md), [decisions](../adr), [history](../history.md) and these guides |

**A camera as the source** takes the same way as a window, so the DLL and the protocol know nothing about it. Which of a camera's formats is used, and when the camera is on, is in the [spec](../spec.md#a-camera-as-the-source); the reasons are in [ADR 7](../adr/0007-a-camera-as-a-source.md).

**To do something new with the picture on the Mac,** write a `FrameSink` and add it to the feed. It is a small Swift protocol in `mac/Sources/DeskCamCore/FrameSink.swift`, and the preview and the sender both use it. A real Mac camera could be another. What that needs is in [ADR 2](../adr/0002-mac-app-without-permissions.md).

Each large choice has a page with its reasons and what was turned down: [docs/adr](../adr). Read the matching one before you change direction.

## The feed protocol

One DeskCam sends its picture to another over one TCP connection, port 47653, inside a private network. The full rules are in [protocol.md](../protocol.md). With the names of the network's own program, which are in the code, it is meant to be enough to build either side in any language. In short:

1. The sender connects. Both sides ask the private network's program on their own computer who the other one is, and close without a byte if it is not a machine of the same user.
2. The sender says HELLO. The receiver answers WELCOME, or first WAIT while it asks its owner about a new machine.
3. The receiver sends CAMERA: the size it wants, and whether an app is using the camera.
4. While the camera is in use, the sender sends FRAME messages with H.264. The receiver sends KEY when it needs a key frame.
5. A side that has been silent for 2 seconds sends PING. A side that ends the connection sends CLOSE with a reason.

![The messages in order. The sender sends HELLO. The receiver answers WAIT, only for a new machine, then WELCOME and CAMERA. The sender sends FRAME while the camera is in use, and the receiver sends KEY when it needs a key frame. Both send PING after 2 seconds of silence, and CLOSE with a reason.](../../site/img/diagrams/protocol.svg)

Keep these rules in any change:

| Rule | Why |
| --- | --- |
| Listen on the private network's address only, never on all addresses | The protocol adds no encryption. It relies on that network's. |
| Send and Receive are off at every start, and their state is never saved | Nobody should send without knowing it |
| Check every message before you use it, in the order of [section 8](../protocol.md#8-checks-before-use) | Everything from the network is untrusted |
| When the connection falls behind, skip a picture before encoding it | Otherwise the delay builds up |

**Test your side against the samples.** `tests/protocol/samples` holds whole connections, good and bad, each beside the exact text that a correct reader gives. To change a sample, change the generator and run it:

```sh
bun tests/protocol/generate.ts
```

## Fork from a feature

DeskCam was built one feature at a time, and each is a place to start from. The table in [history.md](../history.md#choose-a-commit) gives the commit just before and just after each one. Below it you find what was asked, why it was built that way, and what was turned down.

| You want | Start just after |
| --- | --- |
| A plain window camera for Windows, without cropping or network code | 1. A window or monitor as a camera |
| The whole Windows app without the Mac or the network | 2. Hide title bar |
| The Mac app without network code, for another use of the picture | 4. The Mac app |
| Only the protocol, to write either side anew | 5. The protocol |
| The Windows and Mac apps with a camera as the source, and only the first parts for Linux | 9. A camera as the source |
| Everything as it is now, with the Linux app | The newest commit on `main` |

Take the commit from that table and put it in place of `COMMIT`:

```sh
git clone https://github.com/princemanjee/DeskCam.git deskcam-fork
cd deskcam-fork
git switch -c my-fork COMMIT
bun run build
bun run check
```

On a Mac, this works from feature 4 on. Before that there is only the Windows app.

**Give your fork its own names before you run it beside the original.** Otherwise the two get in each other's way: they would share the camera DLL, the shared memory and the settings. [Rebuild or fork](../history.md#rebuild-or-fork) lists each name and the file it is in.

Found a bug, or built something worth sharing? [Open an issue](https://github.com/princemanjee/DeskCam/issues) and let me know.
