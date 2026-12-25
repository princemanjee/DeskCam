# About on the Mac: Try it results, 2026-12-24

`bun run check`: 60 Swift tests and 96 others pass. `bun run e2e`: all passed. The dialog was looked at in a test copy of the app with its own identifier; no other DeskCam was running.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Open About while the picture is in use | Pass | `e2e`: 48 pictures arrived at the test receiver in the 1.5 s around it, at most 34 ms apart, and sending went on after it was closed. |
| 2. Click the link | Pass, pressed through accessibility | The default browser opened `https://cv.princerehman.com/DeskCam/`. The page was not published yet, so it said "not found". |
| 3. Choose About twice | Pass | One window, in `e2e` and in the test copy. |
| Light and dark | Pass | Both looked at. Dark was forced on the same panel code in a small program, and switched while the panel was open; the system's own setting was not changed. |

Not tested: a click with the mouse, and whether the dialog comes in front of other apps. The screen of the Mac was locked.
