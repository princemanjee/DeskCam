# What is unfinished or untested

As of 2026-12-24, after Task P1.SS2.SH1.T1, and as of commit `8110e83`, the end of T10, with O5 and O8 brought up to date for the Mac's receiver, and with the Windows app's sending from Task P6.SS1.SH1.T1 (`78ed455`). On 2026-12-25 Task P6.SS1.SH1.T3 ran every way between real computers: N14 is gone, and N17 is what is left of it. Taken from [verification.md](verification.md), the tests and the code. This list decides nothing about new features. The numbers stay as they were: N1, N2 and N3 are shown now and gone from the list.

- **Needed:** [spec.md](spec.md) promises it, and it does not work or no record shows it working. A stand-in counts as proof, unless it replaces the very thing that is promised.
- **Optional:** everything else.

**Nothing on this page is known to be broken.** Every needed item is a promise without proof.

## Needed

| # | Promise in the spec | What is missing | Evidence |
| --- | --- | --- | --- |
| N4 | Windows: a tray notification when the source closes, and when the sending machine ends | Windows confirms each one to DeskCam, but none was seen on the screen: *Do not disturb* was on. With it off, `bun run e2e` reads them from the screen. | verification.md, *The promises never shown on Windows* |
| N5 | Mac: the resolution and Hide title bar are remembered | Stored in the code, but no test or record starts the app again to see it. Windows is tested. | `mac/Sources/DeskCamApp/Engine.swift` |
| N6 | Windows: `--uninstall` removes the DLL, also while Windows' camera service has it loaded | Tried only with a DLL that nothing had loaded. A loaded one is renamed, and Windows should delete it at the next restart; that was never tried, and no test for it is left in the e2e file, because it rewrites the PC's system list of files to delete at restart. | `MoveAway` in `src/app/setup.cpp` |
| N7 | Windows: nothing listens when the real Tailscale is switched off | The owner's Tailscale was not switched off. A stand-in gave its answers, and a test took the address away. That the real one takes its address away from Windows is assumed. | `Receiver::Listen` in `src/app/receiver.cpp` |
| N8 | Windows: Hide title bar, for any window | Never on a real display with a scale other than 100 %. A test window imitated 125, 150 and 200 %. | verification.md, *Hide title bar* |
| N9 | Mac: follow the window and hide its title bar | Never on a Retina monitor, with more than one monitor, or with a full-screen window in the app. For Retina and full screen there are only unit tests of the arithmetic. | verification.md, *DeskCam for the Mac* |
| N10 | Both: black, or trying again, when a machine sleeps | No computer slept. The apps only got the message that the system sends. | verification.md, *A busy picture* |
| N11 | Both: only machines of the same owner | No machine of another user, shared or tagged was on the network. Refusing them is tested with made-up answers from Tailscale, for which the names of two fields come from its source. | verification.md, *Protocol* and *Receive* |
| N12 | Mac: *Stop Sharing* does the same as Stop, and opening DeskCam twice opens the picker | No record, no test | `mac/Sources/DeskCamApp/Engine.swift`, `mac/Sources/DeskCamApp/AppDelegate.swift` |
| N13 | Windows 11 from build 22000 | Tried only on build 26300 (26H2), none older | verification.md, *The promises never shown on Windows* |
| N17 | Mac to Mac | Shown for a minute between two copies of the app on one Mac, with made-up answers from Tailscale. The owner has one Mac. | verification.md, *Every way between real computers* |
| N15 | Windows: another tray icon while it sends | Not seen on the screen. The e2e test does not look for one. | `tests/e2e_tests.cpp` |
| N16 | Mac: a camera of the Mac as the source | Never with a real camera, and never with macOS's own question for the permission. The tests use made-up cameras. Opening a camera, choosing its format, not mirroring it and noticing that it was unplugged are written by Apple's documents and have not run. | verification.md, *A camera on the Mac*; `mac/Sources/DeskCamApp/SystemCameras.swift` |

| N17 | Windows: a camera of this PC as the source | Never with a real camera, only with a virtual one made by the tests. So its light, its real formats, a real unplugging and the refusal by the privacy settings were not seen. | verification.md, *A camera on Windows*; `src/app/cameras.cpp` |

## Optional

| # | What | Evidence |
| --- | --- | --- |
| O2 | The Mac's picture was never looked at in a call app on the PC, only by a program that reads the camera | verification.md, *A busy picture* |
| O3 | A real loss of the network, a real relay and lost packets. A break of ten seconds and slow links were made by a program on the Mac. | the same |
| O4 | On a slow link the picture stands still for 0.4 to 0.7 s when everything changes, and is up to 1.4 s late in the first second | the same |
| O5 | Between the two Windows PCs only 1280x720 was measured, and only over the internet. The second PC was never set up for the camera, so what it received was read from the memory that the camera reads. | verification.md, *Every way between real computers* |
| O6 | While it is not sending, the Mac app goes on recording the source with the preview closed, until *Stop* | `follow()` in `mac/Sources/DeskCamApp/AppDelegate.swift` |
| O7 | The Mac app is not a camera. It needs Apple's membership, 99 USD a year. | [ADR 2](adr/0002-mac-app-without-permissions.md) |
| O8 | The Mac is no camera for call apps. It sends and receives; as a camera it needs O7. | Task P1.SS1.SH1.T5.D2; the spec does not promise it |
| O9 | Windows decodes without the GPU: 15 % of one core at 720p, 25 % at 1080p | verification.md |
| O10 | macOS before 27.2.1 was never tried. The README says 15.2 or later. | verification.md, *DeskCam for the Mac* |
| O11 | The site was never published, and `site:publish --yes` only ran against a repository made by its test. | `scripts/pages.test.ts`; the owner: "private for now" |
| O12 | The design of the Mac app and the feed is not in the repository, although its Task asked for it in `docs/`. ADR 3 to 5 now hold its reasons. | Task P1.SS1.SH1.T3; no commit has the file |
| O13 | That the title bar was gone on the PC in the second real run is written only in the plan, which is not in this repository, and not in verification.md | acceptance of P1.SS1.SH1.T9 |

Limits that are known and accepted, such as the lower part of some title bars that stays, are in the README and in [history.md](history.md).
