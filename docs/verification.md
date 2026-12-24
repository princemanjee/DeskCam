# DeskCam v1: Try it results, 2026-12-23

`bun run check`: 24 tests pass. `bun run e2e`: 4 tests pass. The end-to-end test presses DeskCam's real controls by window message and reads the real camera with a Media Foundation source reader.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Pick a window | Pass | Picker driven by script, with a Notepad window and with the test window. The tray menu itself was not opened by hand. |
| 2. Live picture, follows the window | Pass | Windows Camera app showed Notepad (screenshot looked at). Moving, resizing and black bars were measured in Media Foundation frames of the coloured test window. |
| 3. Switch to a monitor without restart | Pass | Same open stream: the monitor picture arrived after 78 ms, and the window again after 110 ms. Also done with the Camera app left open. |
| 4. Zoom or Discord | Open | Left to the owner. Chrome (`getUserMedia`, 30 fps) and a DirectShow reader (ffmpeg, 30 fps) both show the picture. |
| 5. Quit | Pass | No DeskCam process and no DeskCam camera after Quit, and also after the process is killed. |

Cost on the owner's PC: 0.00 % of one core with nobody watching, 3.65 % while streaming a 4096x2160 monitor at 1280x720.

# Hide title bar: Try it results, 2026-12-23

Done beside the owner's running DeskCam, which kept its process throughout. The camera DLL is byte for byte the installed one, so no new setup is needed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Pick Notepad | Pass | Real Notepad through the capture code of the camera and preview (picture looked at): starts at its menu. |
| 2. Maximise and resize | Pass | Notepad and Chrome: normal, resized, maximised, and both on a second monitor. Coloured test windows: every edge checked to the pixel in each state on all 7 monitors, and no strip in about 900 frames of live resizing, moving, maximising and restoring. |
| 3. Chrome or Discord | Pass | Both looked at: the tab strip (41 px) and Discord's bar (35 px) are gone. |
| 4. Turn Hide title bar off | Pass | Menu command sent to the test copy, real camera read: the whole window is back at once, and the choice is kept after a restart. |

Not tested on real hardware: a display scale other than 100 %, as all 7 monitors are at 100 %. The heights are measured from the window, not assumed. A test window that changes its caption height and size at once, as at 125, 150 and 200 %, is followed to the pixel. The arithmetic for old apps that Windows stretches is covered only by a unit test.
