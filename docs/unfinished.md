# What is unfinished or untested

As of commit `8110e83`, the end of T10, with O5 and O8 brought up to date for the Mac's receiver. Items shown later on the Mac, on 2026-12-24 and 25 (N12, and parts of N5 and N9), are no longer listed (written at commit `78ed455`). Taken from [verification.md](verification.md), the tests and the code. This list decides nothing about new features.

- **Needed:** [spec.md](spec.md) promises it, and it does not work or no record shows it working. A stand-in counts as proof, unless it replaces the very thing that is promised.
- **Optional:** everything else.

**Nothing needed is known to be broken.** Every needed item is a promise without proof. One fault that was seen in a test run and is not explained is O15.

## Needed

| # | Promise in the spec | What is missing | Evidence |
| --- | --- | --- | --- |
| N1 | Windows: covering the window does not break the picture | Never shown on Windows. It was on the Mac. | The Try it results name moving, resizing and black bars. The test windows in `tests/capture_tests.cpp` and `tests/e2e_tests.cpp` are always on top. |
| N2 | Windows: a window that blocks capture is black | Never tried | No record, no test |
| N3 | Windows: a second app that opens the camera is normally refused | Never tried. The camera also tells Windows that its stream may be shared (`MF_DEVICESTREAM_FRAMESERVER_SHARED`), so the answer is not obvious. | `src/source/media_stream.cpp`; no record, no test |
| N4 | Windows: a tray notification when the source closes, and when the sending machine ends | Black and the menu text are tested. That the notification appears is not. | `tests/e2e_tests.cpp` never looks for one |
| N5 | Windows: the resolution is remembered | Stored in the code, but no test or record starts the app again to see it. Hide title bar on Windows is tested. | `src/app/main.cpp` |
| N6 | Windows: `--uninstall` undoes the setup | No record that it was ever run | `src/app/setup.cpp`; no test |
| N7 | Windows: without Tailscale nothing listens, the menu says so, and DeskCam looks again every 3 seconds | Tested only for a connection that is already there. The tests listen on 127.0.0.1 and skip the search for Tailscale's address. | `Receiver::Listen` in `src/app/receiver.cpp`; `tests/receiver_tests.cpp` |
| N8 | Windows: Hide title bar, for any window | Never on a real display with a scale other than 100 %. A test window imitated 125, 150 and 200 %. | verification.md, *Hide title bar* |
| N9 | Mac: follow the window and hide its title bar, also in full screen | Full screen is shown (2026-12-25). Never on a Retina monitor or with more than one monitor: the Mac Studio has one ordinary 1920x1080 monitor. For Retina there are only unit tests of the arithmetic. | verification.md, *DeskCam for the Mac* and *Promises on the Mac, on 027f3a3* |
| N12 | Mac: opening DeskCam twice opens the picker, and *Stop Sharing* does the same as Stop | Not shown since 2026-12-25: macOS's picker does not present on this Mac, and the same happens on the pre-merge head. Cause not known; a decision on restarting macOS's capture service is open. | verification.md, *Promises on the Mac, on 027f3a3* |
| N10 | Both: black, or trying again, when a machine sleeps | No computer slept. The apps only got the message that the system sends. | verification.md, *A busy picture* |
| N11 | Both: only machines of the same owner | No machine of another user, shared or tagged was on the network. Refusing them is tested with made-up answers from Tailscale, for which the names of two fields come from its source. | verification.md, *Protocol* and *Receive* |
| N13 | Windows 11 from build 22000 | Which build it was tried on is not recorded | verification.md names none |

## Optional

| # | What | Evidence |
| --- | --- | --- |
| O2 | The Mac's picture was never looked at in a call app on the PC, only by a program that reads the camera | verification.md, *A busy picture* |
| O3 | A real loss of the network, a real relay and lost packets. A break of ten seconds and slow links were made by a program on the Mac. | the same |
| O4 | On a slow link the picture stands still for 0.4 to 0.7 s when everything changes, and is up to 1.4 s late in the first second | the same |
| O5 | The Mac can receive since P6.SS1.SH1.T2, but only from a sender on the same Mac so far. No second computer, Mac or PC, has sent to it. | verification.md, *The Mac receives* |
| O6 | While it is not sending, the Mac app goes on recording the source with the preview closed, until *Stop* | `follow()` in `mac/Sources/DeskCamApp/AppDelegate.swift` |
| O7 | The Mac app is not a camera. It needs Apple's membership, 99 USD a year. | [ADR 2](adr/0002-mac-app-without-permissions.md) |
| O8 | Windows cannot send. The Mac receives now, and shows the picture in its preview; as a camera for call apps it needs O7. | Task P1.SS1.SH1.T5.D2; the spec does not promise it |
| O9 | Windows decodes without the GPU: 15 % of one core at 720p, 25 % at 1080p | verification.md |
| O10 | macOS before 27.2.1 was never tried. The README says 15.2 or later. | verification.md, *DeskCam for the Mac* |
| O11 | The site was never published, and `site:publish --yes` only ran against a repository made by its test. | `scripts/pages.test.ts`; the owner: "private for now" |
| O12 | The design of the Mac app and the feed is not in the repository, although its Task asked for it in `docs/`. ADR 3 to 5 now hold its reasons. | Task P1.SS1.SH1.T3; no commit has the file |
| O13 | That the title bar was gone on the PC in the second real run is written only in the plan, which is not in this repository, and not in verification.md | acceptance of P1.SS1.SH1.T9 |
| O14 | Mac: where a user finds *Stop Sharing* for DeskCam. The panel behind macOS's purple menu bar icon named only RustDesk, which was recording the screen at the same time, and not DeskCam. Not tried without another app recording. | verification.md, *Promises on the Mac* |
| O15 | Mac: why the picture of a full-screen window was black in one test run, and perhaps in a second. It did not come again. | verification.md, *Promises on the Mac* |
| O16 | Mac: one of 62 pictures on the third machine was not the own window in one `e2e` run (receive check). The second run had none; the cause is not known. | verification.md, *Promises on the Mac, on 027f3a3* |

Limits that are known and accepted, such as the lower part of some title bars that stays, are in the README and in [history.md](history.md).
