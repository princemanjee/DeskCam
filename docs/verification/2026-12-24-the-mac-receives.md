# The Mac receives: Try it results, 2026-12-24

Mac with an M3 Ultra, macOS 27.2.1, version 1.106.3 of the private network's program. The sender was a second copy of the real Mac app in the test program, over 127.0.0.1, with made-up answers from the private network: **no second computer has sent to the Mac yet.** *(Since then one has: [Every way between real computers](2026-12-25-every-way-between-real-computers.md).)* `bun run check`: 86 Swift and 104 other tests pass, 26 of them about the receiver. The owner's DeskCam kept its process, and the tests have settings of their own. The protocol was not changed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. The preview shows the sender's window at 30 pictures a second | Pass | `e2e`: 30.0 a second were given to the preview over 3 s. Single pictures of the preview, taken off the screen 70 times in that time, had the moving bar at another place 69 times. In earlier runs a lasting capture of the preview saw 90 different places in 3 s, at most 24 ms apart. One picture was looked at. |
| 2. A machine that is not allowed yet | Pass | `e2e`: DeskCam asks. *Refuse*: the sender is told, no picture comes, and it is not asked about again until Receive is next switched on. *Allow*: pictures come, and *Allowed machines* has it. The question was looked at. |
| 3. Close the preview, open it | Pass | `e2e`: closed or minimised, the sender's capture ends and no picture comes. Opened, the bar is on the screen again. |
| 4. Restart | Pass | `e2e` quits with Receive on and a sender connected, and starts again with the same settings: Receive is off, nothing listens, and the machine is still allowed. |
| 5. `bun run check`, `bun run e2e` | Pass | Both on the code with `main` merged in; `e2e`: all 115 checks. The full run before that failed, because macOS gave no pictures to any capture (see below). |

Also shown:

- **Both at once:** while the other Mac's picture was in the preview, this Mac sent its own window to a third receiver. None of the 62 pictures sent was the received one. In the code, received pictures go to the preview only and never into the feed that is sent.
- **Every bad sample** (41) against one receiver: each closed with the reason that the protocol asks for, and the receiver stayed.
- **The real private network:** with Receive off nothing listens; with it on, only this Mac's address in the private network, port 47653. A connection from this Mac itself was closed without a byte.
- **1920x1080:** 60 pictures in 2 s.
- **Full screen** with the green button: 31 pictures in a second; the screen was looked at. Not a part of `e2e`, because it takes the monitor: `e2e --receive --full-screen`.
- Four rules were taken out of the code one after the other (the user of an approval, no frames before CAMERA, the time limit for HELLO, dropping frames of the old size): a test failed each time.

Found on the way: after many test runs macOS gave pictures to only one capture on the whole Mac, and later to none. A small program without any code of DeskCam showed the same; single screenshots still worked. The cause is not known. Several test runs had crashed while they captured, which may have to do with it. After macOS's capture service (`replayd`) was restarted, with the owner's approval, everything worked again, also two captures at once. `e2e` no longer needs two captures at once.

Not tested: a second computer, Windows as the sender, answering the question with the mouse (the test program pressed the buttons), real sleep, a relayed link, a monitor as the own source while receiving, and what receiving costs in processor time.
