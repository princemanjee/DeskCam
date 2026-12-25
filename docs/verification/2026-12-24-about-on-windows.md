# About on Windows: Try it results, 2026-12-24

Done with the test copy. The owner's running DeskCam kept its process throughout, and the camera DLL is byte for byte the installed one, so no new setup is needed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Open About while the camera is in use | Pass | `e2e`: a program reads the camera while the source keeps changing colour. With the dialog opening, open and closed, every change was in the picture within 0.1 s. |
| 2. Click the link | Pass, with mouse messages sent to the link | One new tab in the default browser, at `https://cv.princerehman.com/DeskCam/`, and the page was there. |
| 3. Choose About twice | Pass | `e2e`: the same single dialog. |
| Light and dark | Pass | Both looked at, also at 200 %. The real dialog code ran in a small program that read its own copy of the setting, switched while the dialog was open; the system's own setting was not changed. |
| Keyboard | Pass | Tab goes to the link and shows it, Esc closes. |

Not tested: a contrast theme, a larger text size in Windows, moving the dialog between monitors of different scale, and a screen reader.
