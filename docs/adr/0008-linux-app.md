# ADR 8: DeskCam for Linux is a C++ app with Qt, a kernel loopback camera and the desktop's own screen dialog

Status: proposed, 2026-12-24. So far the shared code (L1), Linux machines in the lists of the Windows and Mac apps (L2), the camera device (L3), a window or monitor on Wayland (L4), the app with tray, window and settings (L5), installed cameras (L6), Receive (L7), Send (L8), a window or monitor on X11 (L9) and the package (L10) are built, and it was used on all three desktops, in calls, and with Windows and the Mac (L11). The page, the guides and the About dialogs describe it (L12). What it does and how to build it: [linux-spec.md](../linux-spec.md), which also has the sources and what was tried.

## Decision

1. **C++20 in `linux/`**, on top of `src/core`, with Qt 6 for windows, tray and D-Bus.
2. **The camera is a kernel loopback device** (`v4l2loopback`) named DeskCam, not a PipeWire camera.
3. **On Wayland, the ScreenCast portal** shows the desktop's own dialog and gives the picture through PipeWire. **On X11**, DeskCam reads the window itself through the Composite extension.
4. **Installed cameras come from PipeWire**, through the same code as the Wayland picture.
5. **H.264 with OpenH264**, on the processor.
6. **Hide title bar works on X11 only.** On Wayland the menu item is grey.
7. **First version: Ubuntu 26.04 LTS on x86-64**, with GNOME, KDE Plasma and Xfce, as a `.deb`.
8. **The protocol stays at version 1.** Only the list of machines to send to gains `linux`.

## Why

| Choice | Reason | Turned down |
| --- | --- | --- |
| C++ | The checks on network data, the identity check and the geometry exist in `src/core` and are tested. They compile on Linux after one line is changed. | Another language: a fourth reader of the protocol |
| Qt 6 | One library has the tray, D-Bus with file descriptors, windows, settings and processes | GTK 4: it has no tray, so the tray would be ours to write |
| Kernel loopback | Both large browser engines read kernel cameras by default today, and PipeWire cameras only behind a switch that is off | A PipeWire camera needs no administrator, but most apps would not see it |
| Portal on Wayland | It is the only way that works on both GNOME and Plasma, and it needs no administrator | Interfaces of one desktop each |
| Our own capture on X11 | No portal on Xfce offers a screen. It also gives a window without its title bar. | Leaving X11 out: then no Linux desktop could hide a title bar |
| PipeWire for cameras | One stream code for screen and cameras. It also has the cameras that need `libcamera`. | Reading `/dev/video*` ourselves |
| OpenH264 | Small, BSD licence, decodes the real streams of the project | The larger codec library in Ubuntu is built with GPL parts. Graphics card encoders differ by driver and are not needed for the speed. |
| Ubuntu 26.04 | Its kernel packages include the loopback module **signed**, so Secure Boot can stay on. It is supported until 2031. | Fedora: the module is not in its own packages, and its browser reads PipeWire cameras. Ubuntu 24.04: its module is too old to say when an app reads the camera. |
| `.deb` | It can depend on the kernel module and set its options | Sandboxed and single-file formats can do neither, and a sandbox hides the private network's command |

## Consequences

- An administrator installs the package once. Nothing after that needs one.
- One app at a time can read the camera. The second is refused, as with most webcams.
- The size of the camera cannot change while an app reads it. The choice waits until the app stops.
- **Apps that take cameras from PipeWire may not list DeskCam.** PipeWire looked at the device before DeskCam wrote to it, and does not look again. If the browsers change their default, DeskCam needs a PipeWire camera beside the kernel one. One engine has an open request to do so.
- On Wayland the desktop tells nobody which window was picked or where its title bar ends. The bar stays in the picture.
- ADR 5 said that the apps share no code. Windows and Linux now share `src/core`. A change there needs `bun run check` on both.
- The Windows and Mac apps each had to learn to list Linux machines (L2). An older one cannot send to Linux.
- OpenH264 does not follow every stream that H.264 allows. Senders must leave out long-term reference pictures. A DeskCam for the Mac from before 25 December 2026 uses them, and its picture is smeared on Linux.
- Ubuntu's build of OpenH264 is not covered by the patent terms that its maker gives for its own download. DeskCam ships no codec, but this should be looked at before a public release.
