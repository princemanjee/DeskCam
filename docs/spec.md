# DeskCam v1 spec

How it came about: [history.md](history.md). What is promised here but was never shown to work: [unfinished.md](unfinished.md). Every Task and commit: [breakdown.md](breakdown.md).

DeskCam shows one window, one monitor or one camera of this computer as a webcam named **DeskCam**. This page is about the tray app for Windows 11 (build 22000 or later) and, below, [the Mac app](#deskcam-for-the-mac-first-version). The app for Linux has [a spec of its own](linux-spec.md).

## What v1 does

- **Pick a source.** Tray menu > *Choose source...* lists the monitors, the open windows and the [cameras](#a-camera-as-the-source), with a live preview of the selected one. *Use this source* makes it the picture. The picker opens by itself when DeskCam starts.
- **Be a camera.** Choosing a source starts the camera. Any app that uses Windows cameras can select it.
- **Follow the window.** Moving, resizing or covering the window does not break the picture. All of its content is shown, aspect kept, with black bars where it does not fill the frame.
- **Hide title bar.** On by default and remembered. The camera picture and the preview leave out a window's title bar and frame; the window itself does not change. Off, the whole window is shown. Monitors are never cropped. Limits: see the README.
- **Switch live.** Choosing another source changes the picture inside a running call. The call does not have to reselect the camera.
- **Start / stop.** *Stop camera* removes the camera from Windows; *Start camera* brings it back with the same source.
- **Resolution.** 1280x720 (default) or 1920x1080, both at 30 fps. The choice is remembered.
- **About DeskCam** (after v1) says what it is and its version, and opens its page in the browser. The words: [about.md](about.md).
- **Quit.** The camera disappears, and no DeskCam process is left. The same is true if DeskCam crashes.
- **Idle cost.** DeskCam captures only while an app is reading the camera, the picker is open, or another machine uses the picture that DeskCam sends.
- **Receive from my machines** (after v1). Off at every start. While on, the camera shows the picture of another machine of the same owner in place of a source on this PC. A new machine is allowed once. Rules: [protocol.md](protocol.md).
- **Send to** (after v1) another computer of the owner, by the same rules. Off at every start. The menu lists the owner's Windows PCs, Macs and Linux computers; one that is offline is grey. While it is on, the tray icon is another one, and the menu names the machine and has *Stop sending*. The other machine gets the source of this PC, in the size it asks for.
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
| Sending, and the network is too slow | Pictures are skipped and the rest get coarser. When everything changes at once the picture may stand still for a moment, and when the network gets slow it can be more than a second late: N23 in [unfinished.md](unfinished.md). |
| Sending, and the connection is lost, or a machine slept | DeskCam tries again by itself until *Stop sending*. The menu says so. |
| The other machine refuses, is busy, switches Receive off, has another version or does not answer the first time | Sending is switched off. The menu says why until the next *Send to*, and a tray notification too. |
| The GPU cannot encode the picture | Windows' own encoder does it on the processor. |
| The private network is not running | Nothing listens; the menu says so, and DeskCam looks again every 3 seconds. *Send to* says so and lists nothing. |
| Two apps open the camera at once | Windows decides, as for any webcam: normally the second app is refused. |
| A window blocks capture (DRM, password managers) | It is black, also when it starts to block during a call. This is Windows policy. |

## A camera as the source

Built on Windows, the Mac and [Linux](linux-spec.md#installed-cameras). All three follow the rules *On every system*. Not yet tried with a real camera: [verification.md](verification.md). Reasons and sources: [ADR 7](adr/0007-a-camera-as-a-source.md). "Frame size" is 1280x720 or 1920x1080, whichever DeskCam makes now.

### On every system

- **One source at a time.** A camera takes the place of the window or monitor, also during a call.
- **Never offered:** a camera whose name is `DeskCam` or `DeskCam test copy`, or begins with one of these followed by ` (`.
- **Format.** From the formats the camera offers, take the best by these rules, in this order:
  1. 29 or more pictures a second before fewer. If none has 29, the fastest.
  2. At least as wide and as high as the frame size before smaller.
  3. 16:9 before other shapes.
  4. Among those that are large enough, the smallest. Otherwise the largest.
  5. The rate nearest to 30.
  6. Uncompressed before compressed.
- When the frame size changes while the camera is open, choose again, and reopen the camera only if the format differs.
- **Another shape** is shown whole and centred, with black bars. Nothing is cropped, stretched or turned.
- **Hide title bar** does nothing to a camera. The setting stays as it is for the next window.
- **Never mirrored**, in the camera, the preview or what is sent. Text held up to the camera can be read.
- **No picture for 5 seconds**, at the start or later, counts as a failure. On Windows this counts from when the camera is open, and opening may take 10 seconds: Windows holds a camera back until 5 seconds after it was plugged in.
- Opening and closing a camera never blocks the menu, the picker or the frames.
- The chosen camera is not remembered after a restart, like every other source.

### Windows

- **The list:** monitors, windows, then cameras, as `Camera: <name>`. The second of two equal names gets ` (2)`. A camera is known by its symbolic link, not its name. The list is read again when the picker comes to the front and when a device comes or goes.
- **The camera is on** only while it is selected in the open picker, or while it is the source, Receive is off and an app reads DeskCam. It goes off within 3 seconds after the app stops reading.
- The picker and the running picture share one open camera. Previewing the camera that is on air must not open it twice.
- **Switching:** as for a window. The old picture may stay for 400 ms, then it is black until the camera gives its first picture.

| Case | Picture | What DeskCam says |
| --- | --- | --- |
| Unplugged | Black. The source is cleared, and plugging it in again does not bring it back. | Notification: *The camera was unplugged* / *The camera shows black. Choose another source from the DeskCam menu.* None while Receive is on, unless DeskCam sends too: then *Black is sent now.* |
| Cannot be opened, or gives no picture | Black. DeskCam tries again every 2 seconds while the picture is needed. | *`<name>` gives no picture. Another app may be using it.* |
| Refused by the privacy settings | Black. The same retry. | *Windows does not let DeskCam use the camera. Turn on Settings > Privacy & security > Camera > Let desktop apps access your camera.* |

The last two texts are shown in the preview, the first line of the menu and the tooltip (cut to 100 letters), and once as a notification, titled *No picture from the camera*, until a picture comes or another source is chosen.

## Setup

Windows loads the camera's media source inside its own camera service, so the source DLL must be registered for the whole machine **once**, as administrator. DeskCam offers this at first start (`DeskCam.exe --install`), and again when its DLL is not the same as the installed one. Without it DeskCam does not start. `DeskCam.exe --uninstall` removes the DLL and its registration; the settings and the list of allowed machines stay. Normal use needs no administrator rights.

## What v1 does not do

Audio, effects, overlays, scenes, more than one source at a time, recording, streaming, a signed installer, start with Windows, Windows 10.

# DeskCam for the Mac, first version

The same picture as on Windows, without the camera: a menu bar app with a live preview.

- **Pick a source** with the picker of macOS, also while another source is shown. Cancelling keeps the source. Or [choose a camera](#a-camera-as-the-source-on-the-mac).
- **Follow the window**, hide its title bar (on by default, remembered; limits: see the README), black bars, 1280x720 (default) or 1920x1080 at 30 fps. While the other machine asks for pictures, it decides the size.
- **Start / stop** with the same source. macOS's own *Stop Sharing* does the same as Stop.
- **About DeskCam** says what it is and its version, and opens its page in the browser. The words: [about.md](about.md).
- **Quit** leaves no process.
- **Send to** another computer of the owner over the private network, by [the protocol](protocol.md). Off at every start. The icon changes while it is on; the menu names the machine and has *Stop sending*. The menu lists the owner's Windows PCs, Macs and Linux computers.
- **Receive from my machines.** Off at every start. While on, the preview shows the picture of another machine of the same owner in place of the own source, in the size chosen here. A new machine is allowed once: DeskCam asks, and *Refuse* is the default. *Allowed machines* removes one. It listens on this Mac's address in the private network only. Rules: [protocol.md](protocol.md).
- **Send and receive at the same time.** What is sent is always the own source, never the picture that was received.
- **The preview** can be made as large as the monitor, or full screen with the green button.
- **One way out for the frames** (`FrameSink`): the preview and the sender use it, a camera extension could later.

| Case | Result |
| --- | --- |
| The window is gone, or its app quits | The picture turns black, frames go on, and the menu asks for another source. |
| The window is minimised, or its app only hides it | The last picture stays. |
| The picker is open | The last picture stays until you pick or cancel. |
| DeskCam is opened twice | The running copy opens its picker. |
| Sending, but the other machine's camera is not in use | Nothing is sent, and nothing is captured unless the preview shows it. |
| Sending, and the source stops or is gone | The other machine sees black. |
| Not sending, and the preview is closed | The source is still captured, until *Stop*. |
| Sending, and the network is too slow | Pictures are skipped and the rest get coarser, so that they are not late. |
| Sending, and pictures start again after a pause | Black until there is a new one, never the picture of before. |
| Sending, and the connection is lost, or a machine slept | It tries again by itself until *Stop sending*. |
| The other machine refuses, is busy, switches Receive off or does not answer the first time | Sending is switched off, and the menu says why. |
| Receiving, and the preview is closed, minimised or hidden | The other machine is told that nobody looks, and stops capturing. The picture is back when the preview is. |
| Receiving, and nobody sends | Black, and the preview and the menu say that it waits, or why the last picture ended. |
| The sending machine stops, dies, sleeps or breaks a rule | Black at once, or after 6 seconds when it only fell silent. The preview and the menu say why. |
| A source is chosen while Receive is on | Receive stays on. The source can be sent, and is captured only while it is. |
| Receive is on without the private network | Nothing listens; the menu says so, and DeskCam looks again every 3 seconds. |

### A camera as the source on the Mac

Built, but not yet tried with a real camera: [verification.md](verification.md). The rules *On every system* above apply.

- **The menu:** *Choose camera*, a submenu below *Choose window or monitor...*. It lists the cameras by name, with a check mark at the current one, or *No camera found*. A click shows that camera and opens the preview. A camera is known by its `uniqueID`.
- **Permission** is asked at that click, and only if macOS has not asked before. Opening the menu, starting DeskCam, windows and monitors never ask. Until the answer, the source of before goes on.
- **The camera is on** only while the preview is open and not minimised, or while the other machine asks for pictures. This also holds when DeskCam is not sending, unlike for a window. Otherwise the frames go on, black.
- **Choosing a window or monitor** while a camera is shown does not pause the camera. It goes on until the pick, or after a cancel.
- **Switching:** the last picture stays until the camera gives its first one.
- **Sending** needs no change to [the protocol](protocol.md). The other machine sets the frame size and switches the camera on and off by using its own.

| Case | Result |
| --- | --- |
| Permission refused, now or before | The source of before stays. The menu says: *DeskCam may not use the camera. Allow it in System Settings > Privacy & Security > Camera, then choose it again.* |
| Unplugged | Black, frames go on: *The camera was unplugged. Choose another source.* |
| Cannot be opened, stops with an error, or gives no picture | Black, frames go on: *The camera gives no picture. Choose another source.* *Stop* and *Start* try it again. |
| Unplugged or without a picture while sending | The other machine sees black, and the connection stays. |

Not in this version: a camera for call apps, start at login.
