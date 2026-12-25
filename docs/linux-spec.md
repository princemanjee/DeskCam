# DeskCam for Linux, first version

**There is an app with a package, and it was used on Xfce, GNOME and Plasma, but only in containers and virtual machines.** Of the [breakdown](#breakdown), all of L1 to L12 is done: the shared code, Linux machines under **Send to** on Windows and the Mac, the camera device with the picture for it, a window or monitor on Wayland, the app around them, installed cameras, Receive, Send, a window or monitor on X11 without the title bar, the package, its use on each desktop, in calls and with Windows and the Mac, and the page and guides. There is no download yet. How to use it: [User Guide](guides/user-guide.md#on-linux). [Results](verification.md). The choices in short: [ADR 8](adr/0008-linux-app.md).

DeskCam for Linux does what the Windows and Mac apps do together. It shows one window, one monitor or one installed camera as a webcam named **DeskCam**, and it sends to and receives from every other DeskCam of the same owner.

"Tried" means tried on 24 December 2026 for this document: [what was tried](#what-was-tried). Numbers in brackets lead to the [sources](#sources).

- [What it does](#what-it-does)
- [What it runs on](#what-it-runs-on)
- [Choices and reasons](#choices-and-reasons)
- [How to build each part](#how-to-build-each-part)
- [Tests](#tests)
- [What was tried](#what-was-tried)
- [Not confirmed](#not-confirmed)
- [Breakdown](#breakdown)
- [For the owner to decide](#for-the-owner-to-decide)
- [Sources](#sources)

## What it does

### The window

One window, *DeskCam*, with a line that says what is shown, the live preview and two buttons: **Choose window or monitor...** and **Menu**. It opens at the start. Closing it leaves DeskCam in the tray. On a desktop without a tray, closing it quits.

### The menu

The tray icon and the **Menu** button show the same menu:

| Item | What it does |
| --- | --- |
| Grey line | What is shown now, or why the picture is black |
| **Choose window or monitor...** | Wayland: the desktop's own dialog. X11: our list, monitors first, then windows. |
| **Choose camera** | A submenu with the installed cameras, or *No camera found* |
| **Show preview** | Opens the window |
| **Stop camera** / **Start camera** | Takes the camera away from call apps, or brings it back with the same source |
| **Resolution** | 1280 x 720 (default) or 1920 x 1080, at 30 pictures a second. Remembered. |
| **Hide title bar** | X11: on by default, remembered. Wayland: grey, *Hide title bar (not possible on Wayland)*. |
| **Send to** / **Stop sending** | The owner's computers; one that is off is grey |
| **Receive from my machines** | Off at every start |
| **Allowed machines** | Removes a machine that was allowed. Only there when one was. |
| **About DeskCam** | The words of [about.md](about.md), the version and the link |
| **Quit** | Ends DeskCam |

The camera is there from the start of DeskCam, black until something is picked, so that a call app has it in its list. Whoever picks a source while the camera is stopped starts it again, as on Windows. The desktop does not say which window was picked, so the grey line says *Showing a window* or *Showing a monitor*. More grey lines say when the camera is stopped, missing, or waits for its new size. While DeskCam sends, a line says to whom and how, and while it also receives, another one says what the other machine gets. When sending stopped by itself, the line says why until the next time.

Send and Receive follow [protocol.md](protocol.md) without exception. Both are off at every start, also after a crash. While DeskCam sends, the icon has an arrow.

DeskCam may send and receive at the same time, but **never sends on a picture that it received**. The other machine then gets this computer's own source, or black. Whoever picks a source while DeskCam sends picks it for the other machine, so Receive then stays on, as on Windows.

### At the edges

| Case | Result |
| --- | --- |
| The source window closes, or the desktop's *stop sharing* is used | Black. The menu and a notification ask for another source. |
| The source window is minimised | The last picture stays. X11: black until it is back, if it was minimised already when it was picked. |
| The dialog is cancelled | The source of before goes on |
| No app reads the camera, the window is closed and nobody asks for pictures | Nothing is captured, and an installed camera is off |
| The resolution is changed while an app reads the camera | It changes when the app stops reading. The menu says so. |
| Two apps open the camera | The second is refused |
| DeskCam quits while an app reads the camera | Black |
| DeskCam crashes while an app reads the camera | Black after 1 second |
| The camera device is missing | DeskCam starts, says which command installs it, and can still preview, send and receive into the window |
| DeskCam is started twice | The running copy opens its window |
| The computer goes to sleep | Connections close with reason 9. A sender tries again after waking. |
| The other machine uses the picture again after a pause | Black until the source gives a new picture, never the one of before. A window that stands still gives one at once: GNOME draws it for whoever begins to look, and on X11 DeskCam reads it anew. |
| The connection is lost while sending | DeskCam tries again after 1, 2, 4, 8, 16 and then every 30 seconds, until **Stop sending** |
| A camera is unplugged, busy or without a picture | As [on the Mac](spec.md#a-camera-as-the-source-on-the-mac): black, and the menu says why |
| The private network is not running | As on Windows: nothing listens, and DeskCam looks again every 3 seconds |

**Not in this version:** sound, effects, more than one source, recording, start at login, encoding on the graphics card, other distributions, ARM computers.

## What it runs on

| | First version | Why |
| --- | --- | --- |
| Distribution | **Ubuntu 26.04 LTS** | Its own kernel packages have the loopback module, signed. [1] |
| Desktops | **GNOME** and **KDE Plasma** on Wayland, **Xfce** on X11 | GNOME there has no X11 any more. [2] Xfce still runs on X11 [2], and only there can a title bar be hidden. |
| Processor | **x86-64** | The signed module exists only for it. On ARM it has to be compiled on the computer (tried: it compiles and works). |
| From others | The owner's private network, only for Send and Receive | [protocol.md](protocol.md) |

The code must also compile and pass its tests on ARM, because the containers on the Mac are ARM. That is a test, not a promise to users.

Versions there, read from its packages: kernel 7.0, `v4l2loopback` 0.15.3, PipeWire 1.6.2, portal 1.21.1, Qt 6.10.2, OpenH264 2.6.0, compiler 15.2.

**Later, not now.** Debian 13 has every library. Its loopback module is compiled on the computer. Fedora has no loopback module of its own, and its browser takes cameras from PipeWire. [3] Ubuntu 24.04 has version 0.12.7 of the module, which is too old.

## Choices and reasons

### 1. How a window or monitor is captured

**Wayland: the ScreenCast portal.** The desktop shows its own dialog, and the user's pick is the permission. The picture comes as a PipeWire stream. [4] GNOME and Plasma both offer windows and monitors. [5] No administrator, and no list of our own.

**X11: our own capture.** The Composite extension keeps the whole content of a window in a pixmap, also while it is covered. [6] Tried: a covered window came out complete, without its title bar. The portal is no way here: the two portals for such desktops in Ubuntu 26.04 (`gtk` and `xapp`) do not list ScreenCast in their own files.

Turned down: the interfaces of each single desktop. Each works on one desktop only.

### 2. How the camera is offered

| | Kernel loopback device | PipeWire camera |
| --- | --- | --- |
| Seen by browsers | **Yes, by default** | Only behind a switch. It is off in both large engines, read in their source on 24 December 2026. [7] [8] |
| Seen by other call apps | Those that read `/dev/video*`, the usual way | Those written for it |
| Administrator | **Once**, to install the package | Never |
| Tells us that an app reads it | Yes, by an event (tried) | Yes |

**The kernel device**, because the camera must be seen. It needs `exclusive_caps=1`: one engine leaves out every device that also says that it takes pictures in. [8] With it, the device says "camera" only while DeskCam holds it.

Its weak side: PipeWire lists the device only if it was a camera when the session began. Tried: a device that DeskCam opened later was not listed, also after a change event. It is a known open problem. [9] So an app that takes cameras from PipeWire may not show DeskCam.

### 3. Hide title bar

- **X11: known.** The window manager draws the bar around the app's window, and DeskCam takes only the app's window. The bar's height is in `_NET_FRAME_EXTENTS`. [10]
- **X11, apps that draw their own bar: not known.** The bar stays. Only the shadow is cut, by `_GTK_FRAME_EXTENTS`.
- **Wayland: not known.** The portal says the size and type of a stream, not which window it is or where its content starts. [4] Tried on GNOME: the title bar is part of the picture, for both kinds of apps.

Turned down: guessing from the picture. A wrong guess cuts content.

### 4. H.264

**OpenH264**, for both directions. It is in Ubuntu [11] and has a BSD licence. Tried on an ARM container on the Mac, one thread:

| | 1280x720 | 1920x1080 |
| --- | --- | --- |
| Encoding one picture | 1.9 ms | 4.0 ms, 8.5 at worst |
| Decoding what it encoded | 1.1 ms | 2.1 ms |
| Decoding a High profile stream from the Mac's encoder | | 6.3 ms, 13.8 at worst |

A picture has 33 ms. What it encoded passed every check of `CheckPicture` in `src/core`, and hit 6 and 10 Mbit/s.

**It holds each picture back until the next one** for Main and High streams, which the Mac sends. Tried: 90 pictures in, 89 out, each one late. Calling `FlushFrame` after a picture that gave no output cured it: 90 out, none late.

**It does not follow long-term reference pictures**, which the Mac's encoder used. That trial counted the pictures and did not look at them. L7 did: from the third one on they were smeared, without an error. The Mac now sends without them, and [protocol.md](protocol.md), section 7, forbids them.

Its own description promises only Baseline. [12] That it decodes Main and High is from the trial.

Turned down:

- The graphics card's encoder. It depends on the driver, cannot be tested in a container, and the speed is not needed.
- The larger codec library in Ubuntu. It is built with `--enable-gpl` (read in the library itself), so DeskCam with it would have to follow the GPL.

### 5. The tray

**Qt's `QSystemTrayIcon`.** It speaks the D-Bus tray protocol that all three desktops can show. [13] [14]

| Desktop | Tray |
| --- | --- |
| GNOME on Ubuntu | Yes: Ubuntu installs the extension for it with its desktop [15] |
| GNOME elsewhere | Only after installing that extension |
| KDE Plasma | Yes, built in |
| Xfce | Yes, *Notification Area* in the panel [16] |

Without a tray everything is in the window, so nothing is lost.

### 6. Language, and what is shared

**C++20, in `linux/`, with `src/core`.** Tried with the Linux compiler:

| File in `src/core` | On Linux |
| --- | --- |
| `geometry`, `crop`, `json`, `feed_protocol` | Compile as they are |
| `identity` | One line: `sscanf_s` exists only on Windows. With it changed, all 10 tests of `protocol_tests` pass, with every sample. |
| `frame_channel`, `title_strip`, `camera_ids.h` | Windows only. Not built. |

Nothing in `src/app` is shared. It is made of Windows interfaces. The timing rules of the sender and receiver are copied by reading `src/app/receiver.cpp` and `mac/Sources/DeskCamCore/FeedSender.swift`. What the Windows sender (P6.SS1.SH1.T1) puts into `src/core` is used as it is.

### 7. Package

**A `.deb`**, made by CPack [17], built in a container, attached to a release by hand. It can depend on the kernel module and carry its options. A sandboxed package cannot install a kernel module, and does not see the private network's command.

### 8. Licences

DeskCam is to be MIT. It links all libraries dynamically, from Ubuntu's packages, and ships none of them.

| Library | For | Licence | Beside MIT |
| --- | --- | --- | --- |
| Qt 6 (Core, Gui, Widgets, DBus) | Windows, tray, D-Bus | LGPL 3 [18] | Yes, linked dynamically, with a notice. No Qt module that is GPL only. |
| PipeWire client | Screen on Wayland, cameras | MIT [19] | Yes |
| libxcb, with composite, shm, randr, shape, xfixes | Screen on X11 | MIT style | Yes |
| libyuv | Scaling, camera formats | BSD, 3 clauses | Yes |
| OpenH264 | H.264 | BSD, 2 clauses [12] | Yes. **Patents:** its maker covers the fees only for its own download [20], not for Ubuntu's build. |
| `v4l2loopback` | The camera | GPL 2 or later [21] | Yes: a separate kernel module that we neither ship nor link. Do not copy its header; write the one event number we need. |

The package lists them in `/usr/share/doc/deskcam/copyright`. This is a reading of the licences, not legal advice.

## How to build each part

### Files

```
linux/CMakeLists.txt
linux/src/main.cpp          start, one running copy
linux/src/instance.h        the names of DeskCam and of its test copies
linux/src/menu.cpp          tray, menu, window, About
linux/src/engine.cpp        which source, who needs it, 30 pictures a second
linux/src/composer.cpp      scaling, black bars, BGRA to I420
linux/src/loopback.cpp      the camera device
linux/src/portal.cpp        the ScreenCast dialog
linux/src/screen_source.cpp which picked window or monitor is shown, and when it is gone
linux/src/pw_stream.cpp     PipeWire: screen and cameras
linux/src/cameras.cpp       which cameras are installed, and their formats
linux/src/camera_source.cpp the camera that is shown: when it is on, and how it fails
linux/src/camera_picture.cpp the formats of cameras to BGRA
linux/src/camera_menu.cpp   Choose camera
linux/src/shadow.cpp        where a window is in its picture
linux/src/screen.h          what the app asks of either: Wayland's screen_source or X11's x11_screen
linux/src/x11_screen.cpp    our list with its preview on X11, and what was picked in it
linux/src/x11_capture.cpp   windows and monitors on X11
linux/src/h264.cpp          OpenH264, both ways
linux/src/machines.cpp      the machines that were allowed; the file that asks the private network is beside it
linux/src/sender.cpp        the connection to another machine
linux/src/sending.cpp       Send to and Stop sending in the menu, and what is sent
linux/src/receiver.cpp      the connection of another machine
linux/src/receiving.cpp     Receive in the menu, and the question
linux/src/sleep.cpp         before the computer sleeps, and after
linux/tests/                tests, the made-up portal, the test sender
linux/package/              the package: desktop file, icon, module options, notices, its two scripts
linux/tests/x64/            a PC made of software, to try the package on x86-64
linux/tests/xfce/           the mouse, the session and a made-up private network for the container with a desktop
linux/tests/gnome/  linux/tests/plasma/   these desktops without a screen, and who uses them
linux/tests/call/           a call in a browser, and one in a call app
linux/Dockerfile  linux/vm.yaml
scripts/linux-desktop.ts    the package on Xfce, and measured with Windows and the Mac
scripts/linux-package.ts    makes the package for x86-64 on the Mac, and tries it
scripts/build-linux.ts      started by scripts/build.ts on Linux, as build-mac.ts is on the Mac
```

`src/core` gets a CMake target of its own that both systems use. The root `CMakeLists.txt` stays for Windows.

Application id and name of the desktop file: `io.github.princemanjee.deskcam`, as on the Mac.

### The path of a picture

```
source (BGRA)  > composer > I420, BT.709, video range > loopback device
                                                      > preview
                                                      > OpenH264 > other machine
other machine  > OpenH264 > I420 ---------------------> loopback device, preview
```

- **I420 everywhere.** The encoder takes it, the decoder gives it, and the device takes it as `YU12`. A received picture needs no conversion.
- Scale with libyuv, colour by colour (`ScalePlane`, `kFilterBox`). Not with `ARGBScale`: at a third of the size it takes one pixel of three, and thin lines vanish. And split the colours ourselves: `SplitARGBPlane` without a fourth plane ends the program at some widths, for example 77 (both tried, version 1922). Its public conversion from BGRA uses BT.601, so write the BT.709 one ourselves. With R, G and B from 0 to 1: `L = 0.2126 R + 0.7152 G + 0.0722 B`, `Y = 16 + 219 L`, `Cb = 128 + 224 (B - L) / 1.8556`, `Cr = 128 + 224 (R - L) / 1.5748`. Cb and Cr take the mean of 2x2 pixels.
- `FitRect` gives the black bars.
- Each way out has its own size: the device its own, the sender the one that CAMERA asks for.
- **A source is on only while one way out needs it:** an app reads the camera, the window is shown and not minimised, or the other machine asks for pictures.

"Not minimised" is what the desktop says, and on Wayland it says only that a window need not be drawn. Qt's expose event tells.

Threads: Qt's main thread has the menu and D-Bus, `pw_thread_loop` has PipeWire, one thread makes 30 pictures a second, one each sends and receives. They hand over the newest picture only. Nothing queues.

### The camera device

Module options, in `/usr/lib/modprobe.d/deskcam.conf`:

```
options v4l2loopback devices=1 video_nr=60 exclusive_caps=1 card_label=DeskCam
```

and `v4l2loopback` in `/usr/lib/modules-load.d/deskcam.conf`. The number 60 leaves the low ones to real cameras.

1. Find the device: the `/dev/video*` whose `VIDIOC_QUERYCAP` says driver `v4l2 loopback` and card `DeskCam`. Never go by the number. The logged-in user may open it, by a rule of the system. [22]
2. Set `V4L2_PIX_FMT_YUV420`, the size and `V4L2_COLORSPACE_REC709` with `VIDIOC_S_FMT` on the output side, and 1/30 with `VIDIOC_S_PARM`. Then write one black picture with `write()`. From then on call apps see a camera.
3. **The black picture for a crash:** set the control `timeout_image_io` to 1, open the device a second time, set the same format, take one output buffer with `VIDIOC_REQBUFS` and `mmap`, fill it with black, `VIDIOC_QBUF`, close. Then set the control `timeout` to 1000. Look the controls up by name. A plain `write()` is refused here, and without this step the picture turns green, because all zeros is green.
4. **Who reads:** subscribe to event `V4L2_EVENT_PRIVATE_START + 0x08E00001` with `V4L2_EVENT_SUB_FL_SEND_INITIAL`. Its first 32 bits are 1 while an app reads, else 0. Wait with `poll` and `POLLPRI`. It also comes when the reading app is killed.
5. While an app reads, write 30 pictures a second, also when nothing changed. Otherwise write nothing.
6. **Another size:** only while nobody reads: close, open, set the format again. While an app reads, `VIDIOC_S_FMT` from the open device fails. After a new opening, as after a crash, it succeeds but gives back the old size, so read what it gives. Until then the old size stays, and CAMERA names it to the sender.
7. **Stop camera** and Quit: write one black picture, then close.

If no such device exists, say: *The DeskCam camera is not installed. Run* `sudo apt install linux-main-modules-v4l2loopback-$(uname -r)`, *then restart.* If the module is loaded with a camera of another name, say that another program uses it, and change nothing.

### Wayland

In this order, with Qt's D-Bus on the session bus, service `org.freedesktop.portal.Desktop`:

1. `org.freedesktop.host.portal.Registry.Register` with the application id. [23] If it is missing, go on. **On a connection to the bus that is only for this:** the portal takes the name only before anything else is asked on a connection, and Qt asks on its own one at the start. Without that, the dialog says *An app wants to share your screen* (seen).
2. `ScreenCast.CreateSession`.
3. `SelectSources`: `types` 3 (monitor and window) within `AvailableSourceTypes`, `multiple` false, `cursor_mode` 2 (the pointer is in the picture) if `AvailableCursorModes` has it, no `persist_mode`: the source is not remembered after a restart, as on Windows.
4. `Start`. Response 0 has the stream, 1 is a cancel. Keep the old session until the new one has its first picture, then close it with `Session.Close`.
5. `OpenPipeWireRemote`, then `pw_context_connect_fd`. Connect to `pipewire-serial` by `PW_KEY_TARGET_OBJECT` when the stream has it, else to the node number. [4]

Each call answers by the `Response` signal of a `Request`. Subscribe before calling, with a `handle_token` of our own.

The portal looks into the program that asks, and refuses one that runs with another group than its user (tried with `sg`). GNOME 50 there has version 5 of the interface, without `pipewire-serial`.

The stream:

- Ask for `BGRA`, then `BGRx`, any size, rate 0/1, `maxFramerate` 30/1.
- Buffers: `MemFd` and `MemPtr` only, with `PW_STREAM_FLAG_MAP_BUFFERS`. Then no graphics card code is needed.
- **Ask for `SPA_META_VideoCrop` and use it.** On GNOME the stream of a window is as large as its monitor, and only the crop says where the window is.
- **Cut the shadow.** In `BGRA` the shadow is not opaque. From the middle of each side of the crop, go inwards to the first pixel with alpha 255. If a line has none, do not cut that side.
- The size can change at any time: read the format again at every `param_changed`.
- Nobody needs the source: `pw_stream_set_active(false)`. The session stays, so no dialog comes again.
- A still window sends no pictures. Keep the last one.
- **Gone:** the `Closed` signal of the session, the node that leaves the registry, or the stream in state error. When only the node goes, the stream just pauses and says nothing (tried), so watch the registry.
- **Ask once more after a new size.** GNOME then often draws the window stretched from its old size, with the new size beside it, and sends nothing more while the window is still: 39 of 40 times in the virtual machine. Whoever starts anew gets a right picture. So 0.1 seconds after the last new size, pause the stream and go on.
- Never let PipeWire choose another node when this one is gone (`PW_STREAM_FLAG_DONT_RECONNECT`): that could be a camera.

### X11

Used when Qt runs on `xcb` and `XDG_SESSION_TYPE` is not `wayland`.

- **List:** `_NET_CLIENT_LIST` of the root window with `_NET_WM_NAME`, without our own windows, panels, the desktop and what stays out of the taskbar. Monitors from RandR 1.5.
- **Window:** `RedirectWindow` with `Automatic`, then `NameWindowPixmap`. [6] Name it again after every `ConfigureNotify` with a new size and every `MapNotify`. Read it with `ShmGetImage` 30 times a second. Ask the pixmap for its size, not the window, which can have another one again.
- **Wait 0.2 seconds** after `RedirectWindow` and `MapNotify` before the first picture. Until the app has drawn it again, the pixmap can have parts of what lies over the window.
- **Hide title bar on:** the app's window. Cut `_GTK_FRAME_EXTENTS` if it is there, also with Hide title bar off. **Off:** the window manager's frame, which is the ancestor directly below the root. Keep both all the time, so that the switch also works for a minimised window.
- **Black outside of the window's shape** (Shape extension): the frames of Xfce have round corners, and the pixmap has something else there.
- **Monitor:** `ShmGetImage` of the root window, at the monitor's place. Ask for the place again every second: the X server does not tell of every change (tried).
- **Pointer:** from XFixes, drawn into the picture. Over a window only where that window is the one under the pointer.
- `UnmapNotify` is a minimised window: the last picture stays. `DestroyNotify`: gone.
- A window can vanish between any two calls. Every X error is a normal answer, never an exit.

### Installed cameras

The rules are those of [the spec](spec.md#on-every-system), format order included.

- Connect to the user's PipeWire. The registry lists nodes with `media.class` `Video/Source`; name them by `node.description`, know them by `object.serial`.
- Leave out our own by its name, as in the spec, and also when `api.v4l2.path` is our device. PipeWire writes it `DeskCam (V4L2)`.
- Read the formats from `EnumFormat` of the node. Take raw `YUY2`, `NV12`, `I420`, `BGRx` and `MJPG`. libyuv makes BGRA of each. Then it is a source like any other, not mirrored.
- **Not `MJPGToARGB`** for `MJPG`: it takes the brightness for one from 16 to 235, but in these pictures it goes from 0 to 255. Unpack to I420 first (tried, version 1922). The other formats are BT.601 from 16 to 235, unless the camera says something else.
- The registry does not name the device. Only the node itself does, so ask each one for its properties.
- The node goes away in the registry: unplugged. Stream error, or 5 seconds without a picture: *gives no picture*. A camera that is unplugged can fail a moment before its node goes, so wait 1 second before saying that it gives no picture.
- **Off:** end the stream. PipeWire then closes the device at once (tried). DeskCam does it 2 seconds after nobody needs the picture any more, because call apps open a camera more than once when they start.
- Choosing a camera ends the sharing of a window, opens DeskCam's window and starts a stopped camera. The picture of before stays until the first one of the camera.
- After a failure the camera stays chosen. It is tried again when somebody needs the picture anew, by *Start camera*, or when it is chosen again.
- The second of two equal names gets ` (2)`, as on Windows. A camera with a second sensor, such as an infrared one, is often listed twice.
- PipeWire 1.6.2 cannot read a camera with a control that is a list of numbers, and then no program gets it from the desktop. The kernel's test driver has some (seen). No webcam with one is known.
- No permission question: the app is not sandboxed.

### Send and receive

All of [protocol.md](protocol.md), with these answers for Linux:

| | |
| --- | --- |
| The command | The private network's own, in `/usr/bin`, where its package puts it, by `QProcess` without a shell, 5 seconds |
| Rights | An ordinary user may ask `status` and `whois`. [24] Tried with 1.106.3 without a login: `status` answers, and `whois` for an unknown address ends with exit code 1, as on Windows. |
| Firewall | Nothing to do: the private network's program lets in what comes over its own network card. [25] |
| Bytes that wait in the send buffer | `ioctl(SIOCOUTQ)`. It counts what is on the wire too, like the Mac's number. |
| Sleep | `PrepareForSleep` of `org.freedesktop.login1`, with a `delay` inhibitor for `sleep`. [26] Send CLOSE 9, then close the inhibitor. After waking, check the identity again. |
| Own name in the other's list | The private network calls these machines `linux` |

**Encoder:** `CAMERA_VIDEO_REAL_TIME`, `RC_BITRATE_MODE`, one layer, one slice, one thread, `uiIntraPeriod` 0, no frame skip, no scene change detection, `CONSTANT_ID`, BT.709 and video range in the stream. A key frame on request with `ForceIntraFrame(true)`. A new bit rate with `ENCODER_OPTION_BITRATE`. The bit rate follows the rules in `src/core/bit_rate.cpp`, which Windows uses too.

- **No background detection** (`bEnableBackgroundDetection` off). With it, a still page of text stayed as coarse as its first picture. Without it, it is sharp within a second.
- **A whole new page may not be one large picture.** Left to itself, OpenH264 made one of 350 to 550 KB, which takes a second at 4 Mbit/s. So the sender says how coarse each picture is, and makes one that is too large again, coarser, before it is sent: [T4's results](verification/P7.SS6.SH1.T4.md).

**Decoder:** no error concealment. Call `DecodeFrameNoDelay`, and when it gives no picture, `FlushFrame` at once. Only after `CheckPicture`.

**Receive into the camera** at the size of the device. "In use" is 1 while an app reads the camera or the window is shown and not minimised.

### Change for every DeskCam

Done in L2: `protocol.md`, section 3, tells the sender to list machines whose `OS` is `linux` too, beside `windows` and `macOS`, and the Windows and Mac apps do. The messages did not change, so the version stays 1. An older DeskCam does not list a Linux machine, but can receive from one.

### Settings

`QSettings("DeskCam", "DeskCam")`, in `~/.config/DeskCam/`: `Height`, `HideTitleBar`, and `AllowedMachines` with `StableID`, `UserID` and name for each. The source and the two switches are never stored.

**One running copy:** the D-Bus name `io.github.princemanjee.deskcam`. A second start calls `Show` on it and ends. It passes on `XDG_ACTIVATION_TOKEN`, without which Wayland does not let the window come to the front.

**Notifications** go straight to `org.freedesktop.Notifications`, not through the tray icon, so they come without a tray too.

**Test copy:** `deskcam --test-copy`, as on Windows: another D-Bus name, another settings file, the device `DeskCam test copy`, and, with L7 and L8, `127.0.0.1` in place of the private network. The normal app never does that.

### Package

Name `deskcam`, architecture `amd64`. It installs `/usr/bin/deskcam`, the desktop file, icon, module options and notices.

`Depends`: the libraries, found by CPack, `libqt6waylandclient6`, and `linux-modules-v4l2loopback-generic | linux-modules-v4l2loopback-generic-hwe-26.04 | v4l2loopback-dkms`.

- **`libqt6waylandclient6`** has Qt's part for Wayland. Qt loads it by itself, so CPack does not find it, and Qt's other packages do not bring it.
- **`v4l2loopback-dkms`** is what every signed module calls itself too. An up-to-date kernel of either line brings its own module, and then nothing more is installed. Not `v4l2loopback-modules`, their other name: on ARM, where only kernels for special computers have a signed module, `apt` then installed such a kernel (tried).
- The version 0.9.0-beta.1 is written `0.9.0~beta.1`, which is older than 0.9.0. With a `-` it would be newer.

- After installing: `modprobe v4l2loopback`. If that fails, the package still installs, and DeskCam says what to run.
- After removing: the module is unloaded if nobody uses it and its only camera is DeskCam. The settings stay.
- Ubuntu has two kernel lines, and the module must be of the line that runs. The builder tries both.

## Tests

| Where | What it shows |
| --- | --- |
| **Container on the Mac** (`bun run check` inside it) | All samples; composer; encoder and decoder against each other and `CheckPicture`; sender and receiver on 127.0.0.1; X11 capture with an invisible X server and a window manager; the Wayland path with a made-up portal and a PipeWire test source; an installed camera, also from PipeWire |
| **Virtual machine on the Mac** (`bun run linux:e2e`), made with a real Ubuntu kernel and no visible window | The camera device: names, who reads, sizes, a crash; GNOME without a screen: a real window, picked in the real dialog, with its crop and shadow; an installed camera of the kernel's own test driver (`vivid`), also unplugged; the app itself, used by its tray icon and, without a tray, by its window; a browser that reads the camera; installing and removing the package, on ARM with the compiled module; calls in two browsers, as Ubuntu installs them, and in a call app; Plasma without a screen, with its real dialog, tray and window manager, also with a scale of 125 % |
| **Container with a desktop, on the Mac** (`bun run linux:desktop`), from a ready-made Ubuntu image | The package on Xfce, used with the mouse: picker, tray, menu, notification, resolution, a scale of 125 %. With `--measure`, send and receive with the Mac and with a Windows computer. With `--x64` the same tests for x86-64, played by the Mac |

A container cannot have the camera: the kernel of the containers on the Mac is built without any video device support (tried). All of these run on the Mac. Only `--measure` opens test windows there.

**Needs a real computer,** because neither the container nor the virtual machine can show it. None is asked for: see [question 2](#for-the-owner-to-decide). They are listed in [unfinished.md](unfinished.md).

1. The signed module with Secure Boot on, on a real computer and after a kernel update.
2. A real webcam: its light, its formats, unplugging.
3. Real sleep and waking.
4. What it costs in processor time on x86-64.

The other points that were on this list are shown in [L11's results](verification/P7.SS6.SH1.T2.md): the dialogs and trays, a window on Plasma, calls in browsers and a call app, and a minute each way with Windows and the Mac.

## What was tried

On 24 December 2026, in an Ubuntu 26.04 container and an Ubuntu 26.04 virtual machine (kernel 7.0, ARM) on the Mac. Both were deleted afterwards. No app was built.

| Tried | Result |
| --- | --- |
| `src/core` with the Linux compiler | As in [choice 6](#6-language-and-what-is-shared) |
| OpenH264 with the samples, both sizes, and a stream of the Mac's encoder | As in [choice 4](#4-h264) |
| The loopback device, one writer, readers that come and go | Seen as output only, then as camera only once written to. One reader at a time; the second gets *busy*. The event came at every start, stop and kill. A size change failed while someone read, and worked otherwise. |
| The writer dies while someone reads | After 1 second the prepared black picture. Without it, zeros, which is green. |
| PipeWire and that device | A device written to before the session was listed, the other never |
| GNOME 50 without a screen, two real windows, asked directly and not through the portal | Plain memory buffers work. Crop of 750x570 for a window of 700x520: 25 pixels of shadow on each side, not opaque. The title bar is in the picture. Closing the window ends the stream. |
| X11 with an invisible server, a covered window | Its exact content without the title bar; `_NET_FRAME_EXTENTS` said 18 pixels |
| The kernel of the containers on the Mac | `CONFIG_MEDIA_SUPPORT is not set` |

## Not confirmed

Try these first:

- **The portal's dialog, clicked by a person.** On GNOME and on Plasma a program answers the real dialog, by its accessible names.
- **Plasma, when a pop-up opens.** From its source: the picture of a window then grows. [5] Not tried. Nor was a window whose title bar Plasma draws itself: the test window draws its own.
- **How call apps treat the colours** of the device. It says BT.709; nobody was seen reading that.
- That the module package of either kernel line stays in step with its kernel, over a longer time. On 25 December 2026 it did.
- The signed module on a real computer. L10 used it on PCs made of software, with Secure Boot on.
- Speeds on x86-64. All numbers are from an ARM container on the Mac.
- The H.264 of other Windows encoders in OpenH264. The stream of one Windows laptop works since L11, and the Mac's since L7.
- Which desktop call apps take cameras from PipeWire.

## Breakdown

The ids are only for this list. Real ones come when the owner approves. Every Task ends with `bun run check` on the systems that it touched and with its results in a file of its own under `docs/verification/`.

### Feature 1: Linux can join in

**Sprint 1: the ground.** L1 and L2 can run at the same time.

**L1. The shared code builds and is tested on Linux.** Needs: nothing.

| Item | Work |
| --- | --- |
| L1.W1 | `src/core` as its own CMake target; the portable line in `identity.cpp`; the tests of `core_tests` that need Windows in a file of their own |
| L1.W2 | `linux/CMakeLists.txt`, `scripts/build-linux.ts`, and `scripts/build.ts` that starts it |
| L1.W3 | `linux/Dockerfile`, and `bun run linux:check` on the Mac that runs `bun run check` inside it |

*Try it:* 1. `bun run linux:check` on the Mac passes, with every sample. 2. `bun run check` on Windows passes as before.

**L2. Every DeskCam lists Linux machines.** Needs: P6.SS1.SH1.T1 and T2, which change the same files.

| Item | Work |
| --- | --- |
| L2.W1 | `protocol.md`, section 3: `linux`, and the path of the command on Linux |
| L2.W2 | Windows and Mac: a machine with `OS` `linux` under **Send to**, with a test each |

*Try it:* a made-up Linux machine of the owner is in both menus; one of another user is not.

### Feature 2: a camera on Linux

**Sprint 2: the picture.** L3 first, then L4 and L5 at the same time, then L6.

**L3. The camera device.** Needs: L1.

| Item | Work |
| --- | --- |
| L3.W1 | `composer.cpp`: scaling, bars, BT.709, tested to the pixel |
| L3.W2 | `loopback.cpp`: all seven steps, with the black picture for a crash |
| L3.W3 | `linux/vm.yaml` and `bun run linux:e2e`: starts the machine, loads the module, tests the device, deletes the machine |

*Try it:* 1. A program in the virtual machine reads 30 pictures a second from *DeskCam*. 2. Kill the writer: black within 1.5 seconds. 3. Nobody reads: nothing is written.

**L4. A window or monitor on Wayland.** Needs: L3.

| Item | Work |
| --- | --- |
| L4.W1 | `pw_stream.cpp`: formats, crop, shadow, pause, end |
| L4.W2 | `portal.cpp`, and the made-up portal for the tests |
| L4.W3 | GNOME without a screen in `linux:e2e`: a real window, resized and closed |

*Try it:* 1. The test window fills the picture, without shadow. 2. Close it: black, and a message. 3. Cancel the dialog: the source of before goes on.

**L5. The app.** Needs: L3.

| Item | Work |
| --- | --- |
| L5.W1 | `engine.cpp`: one source, who needs it, 30 a second |
| L5.W2 | Tray, menu, window with preview, notifications, one running copy, settings, test copy |
| L5.W3 | About, with the words of `about.md` and a test that compares them |

*Try it:* 1. Pick, stop, start, change the resolution, quit. 2. Restart: resolution kept, source not. 3. Without a tray, everything is in the window. 4. After Quit no process is left and no call app lists DeskCam.

**L6. An installed camera as the source.** Needs: L4, L5.

| Item | Work |
| --- | --- |
| L6.W1 | The list, without our own camera; the choice of format |
| L6.W2 | Opening, unplugging, errors; off when nobody needs it |

*Try it:* a made-up camera is shown, disappears with a message, and is closed 3 seconds after the last reader.

### Feature 3: between machines

**Sprint 3: both sides at the same time.**

**L7. Linux receives.** Needs: L5.

| Item | Work |
| --- | --- |
| L7.W1 | The private network's command, the listener, the question, *Allowed machines* |
| L7.W2 | The decoder with `FlushFrame`; the picture into the camera and the window |
| L7.W3 | Sleep, silence, every reason in the menu |

*Try it:* 1. The test sender's picture is in the camera at 30 a second. 2. Every bad sample closes the connection, and DeskCam goes on. 3. Restart: Receive is off.

**L8. Linux sends.** Needs: L2, L5.

| Item | Work |
| --- | --- |
| L8.W1 | The encoder; every picture passes `CheckPicture` |
| L8.W2 | **Send to**, **Stop sending**, trying again, the icon |
| L8.W3 | Skipping and the bit rate on a slow link |

*Try it:* 1. L7's receiver shows the picture. 2. Another source while sending: the connection stays. 3. A received picture is never sent on. 4. Restart: Send is off.

### Feature 4: X11 and Hide title bar

**Sprint 4.**

**L9. Windows and monitors on X11, without the title bar.** Needs: L5.

| Item | Work |
| --- | --- |
| L9.W1 | Our list of monitors and windows, with the preview |
| L9.W2 | Capture of a window and a monitor, with the pointer |
| L9.W3 | Hide title bar, on and off |

*Try it:* 1. A covered test window is complete, without its bar, to the pixel. 2. Off: the bar is there. 3. Resize for 10 seconds: no bar in any picture.

### Feature 5: in the owner's hands

**Sprint 5: one after the other.**

**L10. The package.** Needs: L6 to L9.

| Item | Work |
| --- | --- |
| L10.W1 | The `.deb`, with module options, desktop file, icon and notices |
| L10.W2 | Install, use and remove it in the virtual machine; both kernel lines |

*Try it:* a fresh Ubuntu 26.04, one `apt install ./deskcam.deb`, and DeskCam is a camera.

**L11. Ubuntu in the container with its desktop.** Needs: L10.

| Item | Work |
| --- | --- |
| L11.W1 | The points under [Tests](#tests) that a container and a virtual machine can show |
| L11.W2 | Linux with Windows and with the Mac, both ways, a minute each, with pictures a second and delay |
| L11.W3 | What fails is fixed, and its test added |

*Try it:* a window is picked and seen in a call.

**L12. The page and guides.** Needs: L11.

| Item | Work |
| --- | --- |
| L12.W1 | README, guides, product page, `about.md` and all three About dialogs |

*Try it:* no page says that DeskCam is only for Windows and the Mac, and nothing is said that `verification.md` does not show.

## For the owner to decide

1. **Hide title bar and X11 (L9): in the first version?** Recommended: yes. It is the only way to hide a title bar on Linux at all. Without it, the first version is GNOME and Plasma only, and one Task shorter.
2. **Which computer runs Ubuntu for L11?** Decided on 25 December 2026: none. The Ubuntu container with its desktop is used, and the virtual machine of `bun run linux:e2e` for what needs the camera.

## Sources

Read on 24 December 2026. Browsers are not named here, by the owner's rule.

1. [`linux-modules-v4l2loopback-generic`](https://packages.ubuntu.com/resolute/linux-modules-v4l2loopback-generic) in Ubuntu 26.04. The package that it brings calls itself *Signed v4l2loopback module*. Not found for ARM.
2. [Ubuntu 26.04 release notes, Wayland session](https://documentation.ubuntu.com/release-notes/26.04/summary-for-lts-users/#wayland-session), also for the desktops that still run on X11; [GNOME 49 on its X11 session](https://release.gnome.org/49/developers/); [how long Ubuntu releases are supported](https://documentation.ubuntu.com/project/release-team/list-of-releases/)
3. [Virtual cameras missing on Fedora](https://bugzilla.mozilla.org/show_bug.cgi?id=1946916). That Fedora 44 has no `v4l2loopback` was asked of its own package lists.
4. [The ScreenCast portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html); [PipeWire streams](https://docs.pipewire.org/group__pw__stream.html)
5. Plasma: [source types of its portal](https://invent.kde.org/plasma/xdg-desktop-portal-kde/-/blob/master/src/screencast.h), [what a window stream contains](https://invent.kde.org/plasma/kwin/-/blob/master/src/plugins/screencast/windowscreencastsource.cpp). GNOME: [its window stream](https://gitlab.gnome.org/GNOME/mutter/-/blob/main/src/backends/meta-stream-source-window.c).
6. [The Composite extension](https://www.x.org/releases/current/doc/compositeproto/compositeproto.txt)
7. First engine: the setting that ends in `camera.allow-pipewire` is `false` in [its default settings](https://searchfox.org/mozilla-central/source/modules/libpref/init/StaticPrefList.yaml); the [request to switch it on](https://bugzilla.mozilla.org/show_bug.cgi?id=2100117), opened in December 2026
8. Second engine, files in its own source: the PipeWire camera is off by default in `media/capture/capture_switches.cc`. Devices with an output side are left out in `media/capture/video/linux/video_capture_device_factory_v4l2.cc`, and `YU12` is accepted in `v4l2_capture_delegate.cc` beside it.
9. Open problems at [PipeWire](https://gitlab.freedesktop.org/pipewire/pipewire/-/issues/3659) and [WirePlumber](https://gitlab.freedesktop.org/pipewire/wireplumber/-/issues/772)
10. [`_NET_FRAME_EXTENTS`](https://specifications.freedesktop.org/wm-spec/latest/ar01s05.html)
11. [`libopenh264-8`](https://packages.ubuntu.com/resolute/libopenh264-8) in Ubuntu 26.04
12. [OpenH264: profiles and licence](https://github.com/cisco/openh264)
13. [`QSystemTrayIcon`](https://doc.qt.io/qt-6/qsystemtrayicon.html)
14. [Qt's tray over D-Bus](https://github.com/qt/qtbase/blob/dev/src/gui/platform/unix/dbustray/qdbustrayicon.cpp)
15. [Files of `gnome-shell-ubuntu-extensions`](https://packages.ubuntu.com/resolute/amd64/gnome-shell-ubuntu-extensions/filelist), with `ubuntu-appindicators`; Ubuntu's desktop package brings it. [The same extension for other GNOME desktops](https://extensions.gnome.org/extension/615/appindicator-support/).
16. [Xfce's notification area](https://docs.xfce.org/xfce/xfce4-panel/systray). That it shows D-Bus icons was seen on 25 December 2026.
17. [CPack for `.deb`](https://cmake.org/cmake/help/latest/cpack_gen/deb.html)
18. [Qt licences](https://doc.qt.io/qt-6/licensing.html)
19. [PipeWire's licence](https://gitlab.freedesktop.org/pipewire/pipewire/-/blob/master/COPYING). The licences of libxcb and libyuv are in their Ubuntu packages, under `/usr/share/doc`.
20. [OpenH264: questions about patents](https://www.openh264.org/faq.html)
21. [`v4l2loopback`](https://github.com/v4l2loopback/v4l2loopback): options in its README, the reader event and the timeout picture in `v4l2loopback.c`
22. [The system's rule for video devices](https://github.com/systemd/systemd/blob/main/rules.d/70-uaccess.rules.in)
23. [The portal's registry for apps without a sandbox](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.host.portal.Registry.html)
24. The source of the private network's program, version 1.106.3: `ipn/ipnauth/ipnauth.go`
25. The same source: `util/linuxfw/iptables_runner.go`
26. [Inhibitor locks](https://systemd.io/INHIBITOR_LOCKS/)
