# Promises on the Mac, on 027f3a3: Try it results, 2026-12-25

**Later the same day:** N12 passed twice on `ca03520`, with the screen unlocked. See [P1.SS2.SH1.T6](P1.SS2.SH1.T6.md).

Mac with an M3 Ultra, macOS 27.2.1, one 1920x1080 monitor, not Retina. Head `027f3a3`, with `main` merged in. `bun run check`: 87 Swift and 104 other tests pass. `bun run e2e` was run twice. The test copy did all the pressing, and no test app or window is left open. The owner's running DeskCam was not touched.

| Promise | Result | How it was shown |
| --- | --- | --- |
| N5: the resolution and Hide title bar are remembered | Pass | 2026-12-25, `e2e`, both runs: both changed in the test copy's menu, then Quit, no process left, opened again: the menu has the new choices. Changed back, the same. The picture of the restarted copy has 1080 rows with a title bar, then 720 without. |
| N9: a full-screen window | Pass | 2026-12-25, `e2e`, both runs: the window fills the monitor, its whole content from the first row to the last, and no title bar in any frame, also when chosen in full screen. Back as a window: its content only. |
| N9: a Retina monitor, a second monitor | Not shown | This Mac has neither. |
| N12: opening DeskCam twice opens the picker | Passed in six runs, not since | Passed in six whole runs in a row on 2026-12-25, on `da921bf`, before the merge. Since then, on `027f3a3` and later, and on `da921bf` itself, the second open presents no picker: 2026-12-25 runs, and the `--system` part alone. Likely cause found by reading the Mac's log, not by a run: from about 00:33 CST on 2026-12-25 the Mac's screen was locked, and Control Center dropped every picker request with "Ignoring picker request; screen is locked". The picker requests of the copy were handled up to 00:18 CST, before that. The merge is not the cause (`da921bf` fails now too), and there was no leftover test copy or open dialog. `replayd` was restarted twice, which did not help. Not confirmed yet: it needs an `e2e` run on an unlocked screen, which the owner must allow. |
| N12: *Stop Sharing* does the same as Stop | Passed in six runs, not since | Passed in the same six runs. Since then macOS's panel did not appear for the app after three presents, so the button could not be pressed, on `027f3a3` and on `da921bf`. Cause unknown, as above. |

Found on the way:

- **The picker stopped presenting** on this Mac between the acceptance of 06:20 on 2026-12-25 and this run. Nothing in the code path changed. The earlier fix for this symptom was restarting macOS's capture service (`replayd`), with the owner's approval; that is filed as a decision for the owner, and nothing was restarted.
- **One receive check flaked once:** in the first run, 1 of 62 pictures on the third machine was not this Mac's own window (the check counts any picture without blue). The second run had none. The picture was not kept, and the cause is not known.
- A DeskCam process started on 24 December at 22:11 runs from `build/DeskCam.app` in this worktree. It is the owner's, and it was left alone.
