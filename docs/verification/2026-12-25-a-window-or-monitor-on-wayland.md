# A window or monitor on Wayland: Try it results, 2026-12-25

L4 of [linux-spec.md](../linux-spec.md). There is no Linux app yet: a test program did what the app will do, and held the camera. Done with `bun run linux:e2e` on the Mac (M3 Ultra), in a virtual machine with Ubuntu 26.04 (ARM) and GNOME 50.1 without a screen. The path was the whole one: a real window with title bar and shadow, GNOME's real dialog, the camera device, and a reader that takes its pictures as a call app does. A program answered the dialog, by its accessible names and the keyboard.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. The test window fills the picture, without shadow | Pass | A window of 640x360 comes as 640x360, though GNOME gives 668x389 with the shadow. In the camera, each checked pixel along all four edges has the colour of the window; the round corners were left out. With the cut taken out of the code, this test fails. |
| 2. Close it: black, and a message | Pass | The camera is black and stays so. *The window was closed or is no longer shared. Choose another source.* came 3 to 5 ms after the window was told to close, and once. There is no app yet to show it, so this is the text that the app will get. |
| 3. Cancel the dialog: the source of before goes on | Pass | After *Cancel*, the window changed its colour, and the camera showed the new one. Without a source before, the camera stays black. |

Also shown there:

- **Resizing:** four sizes, exact to the pixel. In about 50 sizes one after the other, no picture had a strip of shadow.
- A window that is covered by another one stays whole. A minimised one keeps its last picture.
- A monitor, then a window, then the monitor again, each taking over from the one before. A still window is there each of six times that it is picked.
- While nobody needs the picture, a change of the window is not seen. Afterwards it is there without a new dialog.
- The dialog says *DeskCam wants to share your screen*, once a desktop file with the name of the app is installed. The test installs one.

Found on the real GNOME, and now in the spec:

- **After a new size, GNOME left a wrong picture**: the window stretched from its old size, 39 of 40 times, for as long as the window was still. DeskCam now asks once more when the size has settled, and then it was wrong 0 of 40 times.
- When a window's node goes away, PipeWire only pauses the stream and says nothing. DeskCam watches for the node itself.
- The portal refuses a program that runs with another group than its user.

In the container (`bun run linux:check`), with a made-up portal and made-up screens: 14 tests of the stream, 14 of the portal and 5 of the shadow. They cover, among others, a place of the window that is partly outside of the picture, a buffer that says that it is larger than it is, a stream that changes its size, a portal that is missing, refuses, or crashes while its dialog is open, and a new source that is gone before its first picture. The two with PipeWire ran 48 times under load without a failure. The whole check also passes once for x86-64, which the Mac imitates.

The tests found nothing that reads or writes outside of a picture (address sanitizer), and no race in the code of the stream (thread sanitizer). The thread sanitizer could not follow the portal's tests into Qt.

**The build for Linux was broken on `main`** since Windows' sender was merged: `tests/check.h` used `sscanf_s`, which exists only on Windows. It is now written without it.

With `main` merged in, all three pass again: `linux:check`, `linux:e2e`, and `bun run check` on the Mac with 112 Swift and 106 other tests. One of three runs on the Mac failed before that, and one of six repeats of its sender tests: each time another test that waits for a number of pictures gave up, while the Mac was busy. Nothing under `mac/` was changed here.

Not shown:

- A person who clicks in the dialog, a tray, or a notification.
- KDE Plasma. Nothing of this ran there.
- A real Linux computer, a graphics card, a display scale other than 100 %, more than one monitor, and the pointer in the picture, which is asked for but was not looked for.
- A window that lets the desktop shine through, such as some terminals. Its own first solid pixel is taken for its edge, so it could be cut too far.
- The *stop sharing* of the real GNOME. The message for it was tried with the made-up portal.
- `bun run check` on Windows after the change in `tests/check.h`.
