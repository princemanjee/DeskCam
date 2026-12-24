# DeskCam v1: Try it results, 2026-12-23

`bun run check`: 24 tests pass. `bun run e2e`: 4 tests pass. The end-to-end test presses DeskCam's real controls by window message and reads the real camera with a Media Foundation source reader.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Pick a window | Pass | Picker driven by script, with a Notepad window and with the test window. The tray menu itself was not opened by hand. |
| 2. Live picture, follows the window | Pass | Windows Camera app showed Notepad (screenshot looked at). Moving, resizing and black bars were measured in Media Foundation frames of the coloured test window. |
| 3. Switch to a monitor without restart | Pass | Same open stream: the monitor picture arrived after 78 ms, and the window again after 110 ms. Also done with the Camera app left open. |
| 4. Zoom or Discord | Pass, in one call app | Seen working by the owner, who did not say in which app. So neither Zoom, Discord nor Teams is confirmed by name. Chrome (`getUserMedia`, 30 fps) and a DirectShow reader (ffmpeg, 30 fps) both show the picture. |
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

# DeskCam for the Mac: Try it results, 2026-12-24

Mac Studio, macOS 27.2.1, one 1920x1080 monitor. `bun run check`: 21 tests pass. `bun run e2e`: all pass. The steps below were done in the real `build/DeskCam.app`, with its real menu and Apple's picker, on a coloured test window; pictures of the preview were looked at.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Start | Pass | Icon in the menu bar; menu read. |
| 2. Pick a window | Pass | The preview starts at the first row of content. macOS asked for no permission. A freshly opened app was checked to have none. |
| 3. Move, resize, cover | Pass | Preview looked at. In the end-to-end test, no title bar in any frame of a live resize, and the picture is whole when covered or mostly off the monitor. |
| 4. Pick a monitor | Pass | Chosen while the window was shown. The preview is not in the picture. |
| 5. Quit | Pass | No DeskCam process and no window left. |

Also done in the app: Hide title bar off and on, Stop, Start, cancelling a pick.

Title bars of the apps open on that Mac, through the real engine: Safari, Notes, Finder, Preview and Tips 52 points, TextEdit 32, all equal to what Accessibility reports. Claude and Antigravity: 32 cut, where their own bars are 44 and 48, so a strip stays.

Cost while showing the 1920x1080 monitor at 1280x720 with the preview open: about 6 % of one core, 290 MB.

Found by the Try it, not by the tests: with a window already shown, *Choose* opened macOS's "currently sharing" panel instead of the picker. Fixed by pausing the capture while picking. The tests build their sources without the picker, so they could not see it.

Not tested: a Retina monitor (only the arithmetic, by unit test), more than one monitor, a full-screen window in the app (its rectangles were measured and are in a unit test), macOS versions before 27.2.1.

# Protocol for sending the picture between machines: Try it results, 2026-12-24

A document, samples and their test. No app sends or receives yet, so nothing here was tried between two machines.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. A stranger could build either side | Not tested | Judged by its author only. The test's reader was written from the same rules and gives the expected text for all 81 samples. |
| 2. `bun run check` reads every sample | Pass | On Windows, and the samples also from a fresh clone with `core.autocrlf=true`. |
| 3. Change one byte in a sample | Pass | One random bit changed in each of the 162 sample files in turn, bad ones too: the test failed every time. |

- The pictures in the good samples were decoded with ffmpeg: right size, BT.709 video range, one flat grey, no error.
- The H.264 rules were held against real streams in both sizes from Media Foundation, NVIDIA, AMD and x264. All pass, except AMD's second key frame, which has no SPS and PPS; the document tells the sender to add them. VideoToolbox on the Mac was not tried.
- The identity fields were read from the real `tailscale` 1.106.3 on Windows. A tagged machine, a shared one and one of another user were not there to look at; their samples follow Tailscale's source.
