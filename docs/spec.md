# DeskCam v1 spec

How it came about: [history.md](history.md). What is promised here but was never shown to work: [unfinished.md](unfinished.md). Every Task and commit: [breakdown.md](breakdown.md).

DeskCam shows one window or one monitor as a webcam named **DeskCam**. It is a tray app for Windows 11 (build 22000 or later).

## What v1 does

- **Pick a source.** Tray menu > *Choose source...* lists the monitors and the open windows, with a live preview of the selected one. *Use this source* makes it the picture. The picker opens by itself when DeskCam starts.
- **Be a camera.** Choosing a source starts the camera. Any app that uses Windows cameras can select it.
- **Follow the window.** Moving, resizing or covering the window does not break the picture. All of its content is shown, aspect kept, with black bars where it does not fill the frame.
- **Hide title bar.** On by default and remembered. The camera picture and the preview leave out a window's title bar and frame; the window itself does not change. Off, the whole window is shown. Monitors are never cropped. Limits: see the README.
- **Switch live.** Choosing another source changes the picture inside a running call. The call does not have to reselect the camera.
- **Start / stop.** *Stop camera* removes the camera from Windows; *Start camera* brings it back with the same source.
- **Resolution.** 1280x720 (default) or 1920x1080, both at 30 fps. The choice is remembered.
- **Quit.** The camera disappears, and no DeskCam process is left. The same is true if DeskCam crashes.
- **Idle cost.** DeskCam captures only while an app is reading the camera, the picker is open, or another machine uses the picture that DeskCam sends.
- **Receive from my machines** (after v1). Off at every start. While on, the camera shows the picture of another machine of the same owner in place of a source on this PC. A new machine is allowed once. Rules: [protocol.md](protocol.md).
- **Send to** (after v1) another computer of the owner, by the same rules. Off at every start. The menu lists the owner's Windows PCs and Macs; one that is offline is grey. While it is on, the tray icon is another one, and the menu names the machine and has *Stop sending*. The other machine gets the source of this PC, in the size it asks for.
- **Both at once.** One PC may send and receive at the same time. What it receives goes to its camera only: it is never sent on, so no picture goes round in a loop.

## Behaviour at the edges

| Case | Result |
| --- | --- |
| The source window closes | The camera stays and turns black; a tray notification asks for another source. While Receive is on, the camera shows the other machine, and there is no notification unless DeskCam sends too. A machine that gets the source sees black. |
| The source window is minimised | Windows stops drawing it, so the last picture stays until it is restored. If it was already minimised when it was chosen, or when an app opened the camera, the picture is black until then. |
| The resolution changes | A running camera is removed and added again, so a running call must select DeskCam again. |
| DeskCam is started twice | The running copy opens its picker. |
| Receive is on and no machine sends | Black. The menu says that it waits, or why the last picture ended. |
| The sending machine stops, dies, sleeps or breaks a rule | Black at once, or after 6 seconds when it only fell silent. The menu says why, and a tray notification too. |
| A source is chosen while Receive is on | The source is shown and Receive is off. While DeskCam also sends, the source is for the other machine, and Receive stays on. |
| Another source is chosen while sending | The connection stays, and the other machine sees the new source. |
| Sending, but the other machine's camera is not in use | Nothing is captured for it and no picture is sent. The menu says so. |
| Sending, and the network is too slow | Pictures are skipped and the rest get coarser, so that they are not late. |
| Sending, and the connection is lost, or a machine slept | DeskCam tries again by itself until *Stop sending*. The menu says so. |
| The other machine refuses, is busy, switches Receive off, has another version or does not answer the first time | Sending is switched off. The menu says why until the next *Send to*, and a tray notification too. |
| The GPU cannot encode the picture | Windows' own encoder does it on the processor. |
| Tailscale is not running | Nothing listens; the menu says so, and DeskCam looks again every 3 seconds. *Send to* says so and lists nothing. |
| Two apps open the camera at once | Windows decides, as for any webcam: normally the second app is refused. |
| A window blocks capture (DRM, password managers) | It is black. This is Windows policy. |

## Setup

Windows loads the camera's media source inside its own camera service, so the source DLL must be registered for the whole machine **once**, as administrator. DeskCam offers this at first start (`DeskCam.exe --install`), and again when its DLL is not the same as the installed one. Without it DeskCam does not start. `DeskCam.exe --uninstall` removes the DLL and its registration; the settings and the list of allowed machines stay. Normal use needs no administrator rights.

## What v1 does not do

Audio, effects, overlays, scenes, more than one source at a time, recording, streaming, a signed installer, start with Windows, Windows 10.

# DeskCam for the Mac, first version

The same picture as on Windows, without the camera: a menu bar app with a live preview.

- **Pick a source** with Apple's picker, also while another source is shown. Cancelling keeps the source.
- **Follow the window**, hide its title bar (on by default, remembered; limits: see the README), black bars, 1280x720 (default) or 1920x1080 at 30 fps. While the other machine asks for pictures, it decides the size.
- **Start / stop** with the same source. macOS's own *Stop Sharing* does the same as Stop.
- **About DeskCam** says what it is and its version, and opens its page in the browser. The words: [about.md](about.md).
- **Quit** leaves no process.
- **Send to** another computer of the owner over Tailscale, by [the protocol](protocol.md). Off at every start. The icon changes while it is on; the menu names the machine and has *Stop sending*. The menu lists the owner's Windows PCs and Macs, but only the Windows app can receive.
- **One way out for the frames** (`FrameSink`): the preview and the sender use it, a camera extension could later.

| Case | Result |
| --- | --- |
| The window is gone, or its app quits | The picture turns black, frames go on, and the menu asks for another source. |
| The window is minimised, or its app only hides it | The last picture stays. |
| The picker is open | The last picture stays until you pick or cancel. |
| DeskCam is opened twice | The running copy opens its picker. |
| Sending, but the other machine's camera is not in use | Nothing is sent, and nothing is captured unless the preview is open. |
| Sending, and the source stops or is gone | The other machine sees black. |
| Not sending, and the preview is closed | The source is still captured, until *Stop*. |
| Sending, and the network is too slow | Pictures are skipped and the rest get coarser, so that they are not late. |
| Sending, and pictures start again after a pause | Black until there is a new one, never the picture of before. |
| Sending, and the connection is lost, or a machine slept | It tries again by itself until *Stop sending*. |
| The other machine refuses, is busy, switches Receive off or does not answer the first time | Sending is switched off, and the menu says why. |

Not in this version: a camera for call apps, receiving, start at login.
