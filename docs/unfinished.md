# What is unfinished or untested

As of 2026-12-24, after Task P1.SS2.SH1.T1, and as of commit `8110e83`, the end of T10, with O5 and O8 brought up to date for the Mac's receiver, and with the Windows app's sending from Task P6.SS1.SH1.T1 (`78ed455`). On 2026-12-25 Task P6.SS1.SH1.T3 ran every way between real computers: N14 is gone, and N17 is what is left of it. Taken from [verification.md](verification.md), the tests and the code. This list decides nothing about new features. The numbers stay as they were: N1, N2 and N3 are shown now and gone from the list. Items shown on the Mac on 2026-12-24 and 25 are no longer listed. N12 is gone too: Task P1.SS2.SH1.T6 showed it on 2026-12-25, on `ca03520`, with the screen unlocked.

- **Needed:** [spec.md](spec.md) promises it, and it does not work or no record shows it working. A stand-in counts as proof, unless it replaces the very thing that is promised.
- **Optional:** everything else.

**One needed item is known to be broken: N23.** On a way that gets slow the sender for Windows is more than a second late, as the other two senders were before they were fixed. Every other needed item is a promise without proof. One fault that was seen in a test run and is not explained is O15.

## Needed

| # | Promise in the spec | What is missing | Evidence |
| --- | --- | --- | --- |
| N4 | Windows: a tray notification when the source closes, and when the sending machine ends | Windows confirms each one to DeskCam, but none was seen on the screen: *Do not disturb* was on. With it off, `bun run e2e` reads them from the screen. | verification.md, *The promises never shown on Windows* |
| N6 | Windows: `--uninstall` removes the DLL, also while Windows' camera service has it loaded | Tried only with a DLL that nothing had loaded. A loaded one is renamed, and Windows should delete it at the next restart; that was never tried, and no test for it is left in the e2e file, because it rewrites the PC's system list of files to delete at restart. | `MoveAway` in `src/app/setup.cpp` |
| N7 | Windows: nothing listens when the real private network is switched off | The owner's private network was not switched off. A stand-in gave its answers, and a test took the address away. That the real one takes its address away from Windows is assumed. | `Receiver::Listen` in `src/app/receiver.cpp` |
| N8 | Windows: Hide title bar, for any window | Never on a real display with a scale other than 100 %. A test window imitated 125, 150 and 200 %. | verification.md, *Hide title bar* |
| N9 | Mac: follow the window and hide its title bar, also in full screen | Full screen is shown (2026-12-25). Never on a Retina monitor or with more than one monitor: the test Mac has one ordinary 1920x1080 monitor. For Retina there are only unit tests of the arithmetic. | verification.md, *DeskCam for the Mac* and *Promises on the Mac, on 027f3a3* |
| N10 | Both: black, or trying again, when a machine sleeps | No computer slept. The apps only got the message that the system sends. | verification.md, *A busy picture* |
| N11 | Both: only machines of the same owner | No machine of another user, shared or tagged was on the network. Refusing them is tested with made-up answers from the private network, for which the names of two fields come from its source. | verification.md, *Protocol* and *Receive* |
| N13 | Windows 11 from build 22000 | Tried only on build 26300 (26H2), none older | verification.md, *The promises never shown on Windows* |
| N17 | Mac to Mac | Shown for a minute between two copies of the app on one Mac, with made-up answers from the private network. The owner has one Mac. | verification.md, *Every way between real computers* |
| N15 | Windows: another tray icon while it sends | Not seen on the screen. The e2e test does not look for one. | `tests/e2e_tests.cpp` |
| N16 | Mac: a camera of the Mac as the source | Never with a real camera, and never with macOS's own question for the permission. The tests use made-up cameras. Opening a camera, choosing its format, not mirroring it and noticing that it was unplugged are written by the documents of macOS and have not run. | verification.md, *A camera on the Mac*; `mac/Sources/DeskCamApp/SystemCameras.swift` |
| N18 | Windows: a camera of this PC as the source | Never with a real camera, only with a virtual one made by the tests. So its light, its real formats, a real unplugging and the refusal by the privacy settings were not seen. | verification.md, *A camera on Windows*; `src/app/cameras.cpp` |
| N19 | Linux: the camera with Secure Boot on, and after an update of the kernel | On PCs made of software, with Secure Boot on, the signed module loaded. Never on a real computer, and never after an update. | verification/P7.SS6.SH1.T1.md |
| N20 | Linux: a camera of the computer as the source | Never with a real one, only with the made-up one of the kernel. So its light, its formats and a real unplugging were not seen. | `linux/src/camera_source.cpp`; `bun run linux:e2e` |
| N21 | Linux: black, or trying again, when a computer sleeps | No computer slept. The system went through its steps for sleeping, and waited in place of the last one. | `bun run linux:e2e` |
| N22 | Linux: Send and Receive over the private network | The container is in no private network, so there made-up answers stood in for the command. The Windows laptop that it was measured with had the real one. | verification/P7.SS6.SH1.T2.md |
| N23 | Windows: on a network that is too slow the pictures are not late | On a way that drops from 16 to 4 Mbit/s the senders for Linux and the Mac were up to 1 and 1.5 seconds late, and were fixed. The sender for Windows was left as it was: its encoder makes frames of any size, which is what made the others late, and it has the rules of before for its bit rate. With the new rules for the bit rate alone it got worse on a Windows PC, so it does not have them. Its test, which `bun run slow` runs and `bun run check` does not, fails there: 1563 ms late, and the connection was lost 4 times. That is Task P7.SS6.SH1.T6. | verification/P7.SS6.SH1.T4.md; `tests/sender_tests.cpp` |

## Optional

| # | What | Evidence |
| --- | --- | --- |
| O2 | The Mac's picture was never looked at in a call app on the PC, only by a program that reads the camera | verification.md, *A busy picture* |
| O3 | A real loss of the network, a real relay and lost packets. A break of ten seconds and slow links were made by a program on the Mac. | the same |
| O4 | On a slow link the picture stands still for 0.4 to 0.7 s when everything changes, and is up to 1.4 s late in the first second. Measured on real computers before Task P7.SS6.SH1.T4, which changed the senders for Linux and the Mac. With those it was measured only on a slow way that a test plays. | the same; verification/P7.SS6.SH1.T4.md |
| O5 | Between the two Windows PCs only 1280x720 was measured, and only over the internet. The second PC was never set up for the camera, so what it received was read from the memory that the camera reads. | verification.md, *Every way between real computers* |
| O6 | While it is not sending, the Mac app goes on recording the source with the preview closed, until *Stop* | `follow()` in `mac/Sources/DeskCamApp/AppDelegate.swift` |
| O7 | The Mac app is not a camera. It needs the paid membership for Mac developers, 99 USD a year. | [ADR 2](adr/0002-mac-app-without-permissions.md) |
| O8 | The Mac is no camera for call apps. It sends and receives; as a camera it needs O7. | Task P1.SS1.SH1.T5.D2; the spec does not promise it |
| O9 | Windows decodes without the GPU: 15 % of one core at 720p, 25 % at 1080p | verification.md |
| O10 | macOS before 27.2.1 was never tried. The README says 15.2 or later. | verification.md, *DeskCam for the Mac* |
| O11 | The site was never published, and `site:publish --yes` only ran against a repository made by its test. | `scripts/pages.test.ts`; the owner: "private for now" |
| O12 | The design of the Mac app and the feed is not in the repository, although its Task asked for it in `docs/`. ADR 3 to 5 now hold its reasons. | Task P1.SS1.SH1.T3; no commit has the file |
| O13 | That the title bar was gone on the PC in the second real run is written only in the plan, which is not in this repository, and not in verification.md | acceptance of P1.SS1.SH1.T9 |
| O14 | Mac: where a user finds *Stop Sharing* for DeskCam. The panel behind macOS's purple menu bar icon named only a remote desktop app, which was recording the screen at the same time, and not DeskCam. Not tried without another app recording. | verification.md, *Promises on the Mac* |
| O15 | Mac: why the picture of a full-screen window was black in one test run, and perhaps in a second. It did not come again. | verification.md, *Promises on the Mac* |
| O16 | Mac: one of 62 pictures on the third machine was not the own window in one `e2e` run (receive check). The second run had none, nor had two more on `ca03520`; the cause is not known. | verification.md, *Promises on the Mac, on 027f3a3* |
| O17 | Both: the downloads were never fetched with a browser, so the warnings of Windows and macOS that the Install guide describes were not seen, nor the first setup on a PC that never had DeskCam. | verification.md, *The downloads of 0.9.0-beta.1* |
| O18 | Linux: what it costs in processor time on a real x86-64, and its speed there. The Mac plays that processor, which says nothing about it. | verification/P7.SS6.SH1.T2.md |
| O19 | Linux: there is no download. The package is built by hand, and no release has it. | [releasing.md](releasing.md) |
| O20 | The Mac app of 0.9.0-beta.1 sends a stream that is smeared on Linux. The code has been right since `0286cf4`, which no release has yet. | verification/P7.SS4.SH1.T1.md |
| O21 | Linux: the desktop's dialog for windows can lock itself up after *Share*. The picture then came more than a minute late. Seen twice in the virtual machine; the cause is in the desktop's portal. | verification/P7.SS3.SH1.T3.md |

Limits that are known and accepted, such as the lower part of some title bars that stays, are in the README and in [history.md](history.md).
