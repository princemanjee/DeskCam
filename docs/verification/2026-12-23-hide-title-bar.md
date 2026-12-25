# Hide title bar: Try it results, 2026-12-23

Done beside the owner's running DeskCam, which kept its process throughout. The camera DLL is byte for byte the installed one, so no new setup is needed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Pick a text editor | Pass | A real text editor through the capture code of the camera and preview (picture looked at): starts at its menu. |
| 2. Maximise and resize | Pass | The text editor and a browser: normal, resized, maximised, and both on a second monitor. Coloured test windows: every edge checked to the pixel in each state on all 7 monitors, and no strip in about 900 frames of live resizing, moving, maximising and restoring. |
| 3. A browser or a chat app | Pass | Both looked at: the browser's tab strip (41 px) and the chat app's bar (35 px) are gone. |
| 4. Turn Hide title bar off | Pass | Menu command sent to the test copy, real camera read: the whole window is back at once, and the choice is kept after a restart. |

Not tested on real hardware: a display scale other than 100 %, as all 7 monitors are at 100 %. The heights are measured from the window, not assumed. A test window that changes its caption height and size at once, as at 125, 150 and 200 %, is followed to the pixel. The arithmetic for old apps that Windows stretches is covered only by a unit test.
