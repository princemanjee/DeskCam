# How DeskCam was built

Each feature in the order it reached `main`: what was asked, what was built and why, how it was proven, and which commit to start from if you want to rebuild it or go another way.

- Every Task and commit: [breakdown.md](breakdown.md)
- What is unfinished or untested: [unfinished.md](unfinished.md)
- The large choices: [adr](adr)

Features 1 to 8 were built on 23 and 24 December 2026, and feature 9 on 24 and 25 December, by agents, one for each Task. The reasons come from the Tasks, their decisions, the commits and the documents. Where none was written down, it says *reason not recorded*.

**The first version had no reviewed plan.** It was built straight from one Task. The agent wrote the spec and ADR 1 itself and went on to build. The Tasks after it also hung in one *Default feature* and one *Default sprint*, so the features below were named afterwards.

**The plan files were taken out of the history** before the repository was made public. The commits that only changed the plan are gone, and so are most merges, which had nothing else left to join. The numbers here are those of the history as it is now.

**Not described here:** the other work that reached `main` after feature 8, such as the new site, About, sending from Windows, receiving on the Mac and the app for Linux. `git log --first-parent 8110e83..main` lists it.

## Choose a commit

| Feature | Task | Just before | Just after |
| --- | --- | --- | --- |
| [1. A window or monitor as a camera](#1-a-window-or-monitor-as-a-camera-on-windows) | T1 | `9bd2d52` (only a README) | `c4171f9` |
| [2. Hide title bar](#2-hide-title-bar-on-windows) | T2 | `c4171f9` | `ed688e8` |
| [3. Repository and site](#3-repository-and-site) | T4 | `ed688e8` | `0a61d3f` |
| [4. The Mac app](#4-the-mac-app) | T3, T5 | `0a61d3f` | `477c00f` |
| [5. The protocol](#5-the-protocol-between-machines) | T6 | `477c00f` | `4034015` |
| [6. The Mac sends](#6-the-mac-sends) | T8 | `4034015` | `6e6e344` |
| [7. The PC receives](#7-the-pc-receives) | T7 | `6e6e344` | `8575c2b` |
| [8. The real link](#8-the-real-link) | T9 | `8575c2b` | `3f08586` |
| | T10 | `3f08586` | `8110e83` |
| [9. A camera as the source](#9-a-camera-as-the-source) | P5.T1, the design | `22a8ca0` | `81bf559` |
| | P5.T3, the Mac | `ae855a6` | `e3d350d` |
| | P5.T2, Windows | `5b61a4a` | `f606c22` |

T1 is short for P1.SS1.SH1.T1, and so on. A commit "just after" also holds everything above it in the table.

## Rebuild or fork

```
git clone https://github.com/princemanjee/DeskCam.git deskcam-fork
cd deskcam-fork
git switch -c my-fork <commit>
bun run build
bun run check
```

There are no packages to install.

| | Windows 11 | Mac |
| --- | --- | --- |
| Needs | [Bun](https://bun.sh), the C++ build tools for Windows, version 2022, with the x64 tools and a Windows 11 SDK | Bun, the command line tools of macOS |
| Works from | `c4171f9` | `477c00f`. Before that `bun run build` asks for the C++ build tools for Windows. |
| Makes | `build\DeskCam.exe` and `build\deskcam_source.dll` | `build/DeskCam.app` |
| Then | Start it. It asks once for an administrator, to register the DLL. | Start it. macOS asks for nothing. |

`bun run e2e` tests the real app. On Windows it needs that setup, on the Mac the terminal needs Screen Recording. At `c4171f9` it drives the normal DeskCam; from `ed688e8` it uses a test copy beside it.

**To run a fork beside the original,** give it other names first, or the two get in each other's way:

| What | Where |
| --- | --- |
| Id of the camera DLL | `src/core/camera_ids.h` |
| Folder in Program Files | `src/app/setup.cpp` |
| Name of the shared memory | `src/core/frame_channel.cpp` |
| Camera name, settings, one running copy | `src/app/instance.h`; at `c4171f9` in `src/core/camera_ids.h`, `src/app/main.cpp` and `src/app/ids.h` |
| Port between machines | `src/core/feed_protocol.h` and `mac/Sources/DeskCamCore/FeedMessage.swift` |
| Mac bundle id | `mac/Info.plist` |

The sources of the DLL have not changed since `69cd072`, so going from one of these commits to another should not ask for the setup again.

**Checked for this page, on 2026-12-24:** on a Mac (macOS 27.2.1, Swift 6.4.2, Bun 1.5.0), `bun run build` works at each commit "just after" from `477c00f` on, and `bun run check` passes at `477c00f`. The Windows side was not built again; its results are those of the Tasks.

## 1. A window or monitor as a camera, on Windows

**Asked,** 23 December: "i want to create a mini app that will take a plain windows desktop windo or monitor and convert that to a "web cam" device that i can use" in call apps, "without all the overhead and bloat" of a large capture tool.

**Built:** a tray app with a picker and a live preview. The chosen window or monitor is a camera named DeskCam, at 1280x720 or 1920x1080 and 30 frames a second. The app captures; a small DLL in Windows' camera service hands the frames out; shared memory joins the two.

**Why this way:** the Task named the capture and camera interfaces and left the language open. The rest is in [ADR 1](adr/0001-cpp-wgc-and-mf-virtual-camera.md). Two later choices:
- The DLL builds to the same bytes from the same source, in any folder, so that a rebuild does not ask for the setup again (`69cd072`).
- The picker starts its preview from its own message queue, because capture refuses to start while a screen reader's message is handled (`7d90532`).

**Turned down:** Rust, a DirectShow filter, capture inside the DLL, offering both sizes at once. Sound, effects, scenes, recording and several sources were left out by the Task.

**Main files:** `src/app/main.cpp`, `src/app/picker.cpp`, `src/app/engine.cpp`, `src/app/capture.cpp`, `src/app/setup.cpp`, `src/core/frame_channel.cpp`, `src/source/media_source.cpp`, `src/source/media_stream.cpp`, `scripts/build.ts`

**Commits:** `a111014`, `e2df691`, `7ac90e4`, `7d90532`, `69cd072`, `c4171f9`. No merge commit: `main` moved forward to `c4171f9`.

**Proven:** 24 tests and 4 end-to-end tests; the Windows Camera app, a browser and a separate video tool showed the picture. The owner then answered "deskcam yes" about a call app.

**Known limits:** Windows 11 only. One administrator step for each machine. A change of size takes the camera out of a running call.

**Fork here** for a plain window camera without any cropping or network code. `9bd2d52` is an empty start.

## 2. Hide title bar, on Windows

**Asked,** 23 December, in the answer about the call app: "i want the windows title bar to be removed from display".

**Built:** the picture and the preview leave out the title bar and frame of a window. A tray item, on by default and remembered. Also a test copy of the app, with its own camera and settings, so that tests can run beside a DeskCam in use.

**Why this way:** [ADR 6](adr/0006-title-bar-asked-from-the-window.md). The test copy exists because the owner was using DeskCam and it was not to be stopped.

**Turned down:** cutting by the height of the caption buttons alone. A change to the camera DLL, because it would ask for the administrator again.

**Main files:** `src/app/title_bar.cpp`, `src/core/title_strip.cpp`, `src/core/crop.cpp`, `src/app/instance.h`, `tests/capture_tests.cpp`

**Commits:** `47b87ee`, `ed688e8`. No merge commit: `main` moved forward to `ed688e8`.

**Proven:** every edge to the pixel on 7 monitors, no strip in about 900 frames of moving and resizing; a text editor, a browser and a chat app looked at.

**Known limits:** A system tool that runs as administrator and one other app keep the lower part of their own bar. A maximised text editor loses about 8 pixels. Real display scales other than 100 % were not tried.

**Fork before it** (`c4171f9`) to show whole windows or to crop in another way. **After it** (`ed688e8`) is the whole Windows app without the site, the Mac or the network.

## 3. Repository and site

**Asked,** 23 December: "Yes private for now", with a web page as something the project can publish.

**Built:** a private repository online (made apart from the Task, no commit), a page in `site/`, and a script that lists what it would send and only pushes it with `--yes`.

**Why this way:** the Task allowed no automatic builds at the host, so the site is built here and pushed as a branch. The page claims only what verification.md shows. The scripts were named `pages:build` and `pages:publish`, and became `site:build` and `site:publish` in Task T6 (`9c338fe`), because the tool that ran the Tasks asks to publish whenever it finds a `pages:publish` script.

**Turned down:** a public repository, and keeping the code on one PC without a backup. Publishing: closed twice as "private for now".

**Main files:** `site/index.html`, `scripts/pages.ts`, `scripts/pages.test.ts`, `docs/pages.md`

**Commits:** `0a61d3f`. Later, in T6: `9c338fe`, `4034015`.

**Proven:** 7 tests against a repository on disk. The list was looked at and nothing was sent.

**Known limits:** Pages does not work for this repository while it is private on its plan ([pages.md](pages.md)). The page describes the Windows app only.

**Rebuild:** `bun run pages:build` at `0a61d3f`, `bun run site:build` from `9c338fe` on, on any system. No other feature needs it.

## 4. The Mac app

**Asked,** 23 December: "i would like a mac version of this app", and after the design: "Build", without the camera of another capture tool.

**Designed first** (T3), together with the feed between machines. The design was accepted but never committed. ADR 2 to 5 hold its reasons.

**Built** (T5): a menu bar app with the picker of macOS and a live preview, exactly as a call would get it. It is not a camera.

**Why this way:** [ADR 2](adr/0002-mac-app-without-permissions.md). The frames leave through one interface, `FrameSink`, because the Task wanted a sender and a camera to be added later.

**Turned down:**
- *Feeding the camera of another capture tool that was installed.* The design advised it as the free way. The owner did not want it.
- *A camera named DeskCam.* It needs the paid membership for Mac developers, 99 USD a year. The owner chose the free parts first.
- *Measuring the title bar through Accessibility.* It was built (`317f7ff`) and replaced (`e73382f`), because it is a second, far-reaching permission.
- *A certificate of our own.* Not needed, as macOS asked for no permission.
- *Turning off System Integrity Protection.* It weakens the whole Mac.

**Main files:** `mac/Sources/DeskCamApp/AppDelegate.swift`, `mac/Sources/DeskCamApp/Engine.swift`, `mac/Sources/DeskCamApp/ScreenCapture.swift`, `mac/Sources/DeskCamApp/WindowWatcher.swift`, `mac/Sources/DeskCamCore/FrameFeed.swift`, `mac/Sources/DeskCamCore/FrameSink.swift`, `mac/Sources/DeskCamCore/Composer.swift`, `scripts/build-mac.ts`

**Commits:** `0b55daf`, `317f7ff`, `e73382f`, `51bc1d5`, merge `477c00f`.

**Proven:** 21 tests, the end-to-end run, and all steps by hand in the real app. By hand it was found that *Choose* opened the wrong panel while a window was shown; the capture now pauses for the picker.

**Known limits:** Apps that place their own window buttons keep 12 to 16 points of their bar. A window without the three buttons keeps its bar. A Retina monitor, a second monitor and older versions of macOS were not tried.

**Fork here** (`477c00f`) to add a camera extension or another use of the picture: write a `FrameSink`. This is the Mac app without any network code.

## 5. The protocol between machines

**Asked,** 23 December: "I want a mechanism to make it possible to direct the feed between machines."

**Built:** a document that is enough to build either side, 81 sample connections with the text a correct reader gives, their generator and a test. No app code.

**Why this way:** [ADR 3](adr/0003-h264-over-one-private-connection.md) for the transport and its limits, [ADR 4](adr/0004-only-the-owners-machines.md) for who may connect, [ADR 5](adr/0005-two-apps-one-protocol.md) for samples in place of shared code.

**Turned down:** a commercial system for video over a network, two open ones, and encryption of our own. ADR 3 has the reasons.

**Main files:** `docs/protocol.md`, `tests/protocol/generate.ts`, `tests/protocol/read.ts`, `tests/protocol/identity.ts`, `tests/protocol/protocol.test.ts`

**Commits:** `be56d0c`, `4f8c0f6`. The Task also renamed the site scripts (`9c338fe`) and gave their tests more time (`4034015`).

**Proven:** the test reads all samples, and one changed bit in any of the 162 files makes it fail. The H.264 rules were held against real streams of four encoders on Windows.

**Known limits:** what needs a clock or a live connection is not in the samples. Tagged, shared and foreign machines are samples made from the source of the private network's program.

**Fork here** (`4034015`) to build either side anew, in another language or for another system. The document was changed later, by T8, T7 and T10; take `docs/protocol.md` from `8110e83` for the text that both apps follow.

## 6. The Mac sends

**Asked:** the sending half of the feed. The Task followed the protocol.

**Built:** *Send to* in the menu with the owner's own machines, H.264 with VideoToolbox, *Stop sending*, a changed icon, trying again after a break, and a test receiver.

**Why this way:** ADR 3 and 4. The sender is a second `FrameSink`. The private network is asked when the menu opens. Key frames are made only when asked for, because TCP loses nothing.

**Turned down:** a send buffer as the only brake; about 300 KB of late pictures waited in it.

**Main files:** `mac/Sources/DeskCamCore/FeedSender.swift`, `mac/Sources/DeskCamCore/FeedLink.swift`, `mac/Sources/DeskCamCore/H264Encoder.swift`, `mac/Sources/DeskCamApp/SendMenu.swift`, `mac/Tests/TestReceiver/TestReceiver.swift`

**Commits:** `8281151`, `fbad3fe`, `3e70f29`, `274c9d9`, `6e6e344`.

**Proven:** 51 Swift tests, 27 end-to-end checks about sending, and by hand to a test receiver on the same Mac. Not yet to a second computer.

**Known limits:** it offers Macs too, though none can receive.

**Fork here** (`6e6e344`) for a Mac that sends, with a PC that does not yet receive: to write another receiver. `bun run try:send` shows it on one Mac.

## 7. The PC receives

**Asked:** the receiving half. It was built at the same time as feature 6.

**Built:** *Receive from my machines* in the tray menu, the question for a new machine, a list of allowed machines, decoding with Media Foundation, and a test sender. Received pictures enter the camera through the same shared memory.

**Why this way:** ADR 3 and 4. The camera has one picture, the last one that was asked for, so choosing a source switches Receive off. The new connection of a machine replaces its old one, because after a break the Mac can be back before the PC has noticed; "busy" would have made it give up.

**Turned down:** none recorded beyond ADR 3 and 4. Why it decodes without the GPU: reason not recorded.

**Main files:** `src/app/receiver.cpp`, `src/app/h264_decoder.cpp`, `src/app/machines.cpp`, `src/app/question.cpp`, `src/core/feed_protocol.cpp`, `src/core/identity.cpp`, `tests/sender.cpp`, `tests/receiver_tests.cpp`

**Commits:** `adcef5a`, `a667a60`, `f9df506`, `7c90cea`, `121fdf5`, `8575c2b`. `7c90cea` is a merge that also has work of its own: the replaced connection and `try:receive`.

**Proven:** all 41 bad samples refused, the real app tested with the test sender, then the real Mac: 30.0 pictures a second for a minute, the first one 0.2 s after *Allow*.

**Known limits:** 17 % of one core at 1920x1080. Real sleep, a real relay and a foreign machine were not tried.

**Fork here** (`8575c2b`) for the whole path from Mac to PC as first built. `deskcam_test_sender.exe` sends from Windows, but only a test picture.

## 8. The real link

**Asked:** no words of the owner are recorded for these two Tasks. T9 was the first real run seen from the Mac. T10 was to measure a busy picture, aim under 150 ms, and find the cause of the gap after the first frame.

**Built** in T9: no change to the app. The test now looks for a title bar in every received picture. **In T10,** all on the Mac: a bit rate that follows the link, an encoder that is ready before the first picture, black in place of an old picture after a pause, and `bun run measure`.

**Why this way:**
- The gap of 160 to 180 ms was the first encoder of the program getting ready. It now starts while the connection is made.
- Skipping alone made a slow link 1661 ms late. With the measured rate it was 96 ms ([ADR 3](adr/0003-h264-over-one-private-connection.md)).
- After a break the first picture was 5.6 s old, so it is now black until a new one is there.

**Turned down:** cutting windows that have a title bar but no buttons. macOS does not tell them from windows without a bar, and a bar that stays is better than content that is lost.

**Main files:** `mac/Sources/DeskCamCore/BitRate.swift`, `mac/Sources/DeskCamCore/FeedSender.swift`, `mac/Tests/TestReceiver/Detour.swift`, `mac/Tests/e2e/busy.swift`, `scripts/measure.ts`, `tests/meter.cpp`

**Commits:** T9: `7472bde`, `2f1785e`, `7be5558`, `78613f5`, merge `3f08586`. T10: `9d31a4c`, `bffa60f`, `8110e83`.

**Proven:** between the two real machines, 51 ms at 1280x720 and 56 ms at 1920x1080 from window to camera, with 29.7 and 29.4 new pictures a second. After a break of ten seconds the picture came back within 0.3 s of the network.

**Known limits:** the break and the slow links were made by a program on the Mac. On a slow link the picture stands still for up to 0.7 s when everything changes.

**Fork before T10** (`3f08586`) to try another way of following a slow link. `8110e83` is the state after T10.

## 9. A camera as the source

**Asked,** 24 December: cameras that are already installed on the computer, "as a source in addition to the current sources".

**Designed first** (P5.T1), for both systems: the spec and ADR 7. Then the Mac (P5.T3) and Windows (P5.T2) were built at the same time.

**Built:** on Windows, the cameras are at the end of the list of sources. On the Mac they are in a menu of their own, *Choose camera*. The picture is whole and not mirrored, and can be sent to another computer like any other.

**Why this way:** [ADR 7](adr/0007-a-camera-as-a-source.md).
- A camera takes the same way as a window, so the camera DLL and the protocol did not change, and Windows does not ask for the setup again.
- The camera is on only while its picture is needed. A camera light that stays on for nobody is not acceptable.
- The Mac asks for the camera permission only when a camera is chosen. Windows and monitors still need none.

**Turned down:** cropping in place of black bars, a mirrored picture, and the shared camera mode of Windows, which needs a newer build than DeskCam does and cannot choose the format.

**Main files:** `src/app/camera.cpp`, `src/app/cameras.cpp`, `src/app/camera_capture.cpp`, `src/core/camera_format.cpp`, `tests/camera_tests.cpp`, `mac/Sources/DeskCamApp/SystemCameras.swift`, `mac/Sources/DeskCamApp/CameraCapture.swift`, `mac/Sources/DeskCamApp/CameraMenu.swift`, `mac/Sources/DeskCamCore/CameraFormat.swift`, `mac/Tests/TestCameras/TestCameras.swift`

**Commits:** P5.T1: `6498e22`, merge `81bf559`. P5.T3: `cca2934`, `410709d`, `10f3150`, `bd444a7`, merge `e3d350d`. P5.T2: `5154215`, `fac106b`, `6f08b51`, `59c3e2c`, `232efcb`, `7482561`, merge `f606c22`.

**Proven:** in the real apps, with a virtual camera of the project's own on Windows and made-up ones on the Mac: picking, changing to a window and back, sending, unplugging, and going off when nobody looks. The Windows tests found a picture that was upside down, and a limit that was too short for a camera that was just plugged in.

**Known limits:** **no real camera was ever the source,** on either system. Nor was the real question of macOS or the real refusal of Windows seen. The list is in [unfinished.md](unfinished.md), N16 and N18.

**Fork here** (`f606c22`) for both apps with all three kinds of source. `e3d350d` has it on the Mac only.
