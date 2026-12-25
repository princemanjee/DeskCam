# Promises on the Mac that had no proof: Try it results, 2026-12-24

The Mac's part of N5, N9 and N12 in [unfinished.md](../unfinished.md). Mac with an M3 Ultra, macOS 27.2.1, one 1920x1080 monitor, not Retina. `bun run e2e` has a third part for them, of about 25 seconds. The owner's DeskCam was running and kept its process: the test copy has its own name (`io.github.princemanjee.deskcam.e2e`) and settings, and is opened, pressed and quit by itself.

| Promise | Result | How it was shown |
| --- | --- | --- |
| N5: the resolution and Hide title bar are remembered | Pass | 2026-12-24, `e2e`: both changed in the menu of the test copy, Quit, no process left, opened again: the menu has the new choices. Changed back, the same. The picture of a second process with the same settings has 1080 rows with a title bar, then 720 without. |
| N12: opening DeskCam twice opens the picker | Pass | 2026-12-24, `e2e`: the test copy is opened a second time, as a double-click does. The picker of macOS comes, in the process that was running, and there is no second one. |
| N12: *Stop Sharing* does the same as Stop | Pass | 2026-12-25, `e2e`, six whole runs in a row: the real button in macOS's own panel is pressed once. DeskCam is stopped, no more frames come, the menu is word for word that after *Stop*, and *Start* brings the same window back. The app ran inside the test program, which opens the panel by calling the picker during a capture. |
| N9: a full-screen window | Pass, after a fix | 2026-12-24 and 25, `e2e`, the same six runs: into full screen, chosen while in it, and back to a window. The content is whole, from its first row to its last, and no frame has a title bar. By hand: with another app in front on another Space, the picture stays. See also the black picture below. |
| N9: a Retina monitor, a second monitor | **Not shown** | 2026-12-24: this Mac has neither. |

Found and fixed: when a window left full screen, its title bar was in the picture for about 0.16 s, because DeskCam still held the measure from full screen, where there is no bar to cut. Now the last picture stays until the bar has been measured again.

Found, and left as it is:

- With the pointer at the top of the monitor, macOS slides the title bar over a full-screen window, also in the picture. DeskCam cuts it off, with the content under it. While it slides in, a strip of it was seen in three frames (0.1 s).
- With a window chosen in the picker of macOS, the panel behind macOS's purple menu bar icon did not name DeskCam. It named only a remote desktop app, which was recording the screen at the same time. So where a user finds *Stop Sharing* for DeskCam is not shown (O14).

Not explained:

- **A black picture in full screen**, in one whole run of `e2e` shortly after midnight, also when the window was chosen again there. A run at 23:10 failed the same three checks, but what its picture was is not recorded; a pointer at the top of the monitor failed one of them too, which the test now allows for. Back as a window it was right. It did not come again in the whole runs after that (seven), nor in about ten of this part alone. While Mission Control was open, all pictures of that part were black too, but it was not seen open in that run. `e2e` now says what was in front and when the Mac was last used, should it come again.
- *Stop Sharing* did nothing in two runs on 2026-12-24, when macOS was asking whether the terminal may go on recording the screen and the test pressed the button at once. It now waits until the panel is open. Which of the two it was is not known.
- macOS does not always open its panel when it is asked, so the test asks up to three times.
