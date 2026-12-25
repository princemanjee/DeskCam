# DeskCam for the Mac: Try it results, 2026-12-24

Mac with an M3 Ultra, macOS 27.2.1, one 1920x1080 monitor. `bun run check`: 21 tests pass. `bun run e2e`: all pass. The steps below were done in the real `build/DeskCam.app`, with its real menu and the picker of macOS, on a coloured test window; pictures of the preview were looked at.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Start | Pass | Icon in the menu bar; menu read. |
| 2. Pick a window | Pass | The preview starts at the first row of content. macOS asked for no permission. A freshly opened app was checked to have none. |
| 3. Move, resize, cover | Pass | Preview looked at. In the end-to-end test, no title bar in any frame of a live resize, and the picture is whole when covered or mostly off the monitor. |
| 4. Pick a monitor | Pass | Chosen while the window was shown. The preview is not in the picture. |
| 5. Quit | Pass | No DeskCam process and no window left. |

Also done in the app: Hide title bar off and on, Stop, Start, cancelling a pick.

Title bars of the apps open on that Mac, through the real engine: five apps that come with macOS, a browser and the file manager among them, 52 points, and a text editor 32, all equal to what Accessibility reports. Two apps that place their own window buttons: 32 cut, where their own bars are 44 and 48, so a strip stays.

Cost while showing the 1920x1080 monitor at 1280x720 with the preview open: about 6 % of one core, 290 MB.

Found by the Try it, not by the tests: with a window already shown, *Choose* opened macOS's "currently sharing" panel instead of the picker. Fixed by pausing the capture while picking. The tests build their sources without the picker, so they could not see it.

Not tested: a Retina monitor (only the arithmetic, by unit test), more than one monitor, a full-screen window in the app (its rectangles were measured and are in a unit test), macOS versions before 27.2.1.
