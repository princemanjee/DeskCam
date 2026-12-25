# Windows sends: Try it results, 2026-12-24

On Windows 11 build 26300. `bun run check`: 79 C++ tests and 99 others pass. After merging `main` again (2026-12-25, `e3d350d`), `bun run check`: 104 C++ tests and 104 others pass. `bun run e2e`: 10 capture tests and 19 others pass. Those first runs of `e2e` failed on another task's test copy, which held the test copy's tray; they were run again once it had exited. Before that merge, `bun run e2e` passed 21 on 2026-12-24. Two test copies of the app ran on one PC, each with its own camera, settings and port on 127.0.0.1, and a stand-in for the private network. The owner's running DeskCam was not touched. The camera DLL is byte for byte the installed one, so no new setup is needed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. The receiver's camera shows the sender's window at 30 pictures a second | Pass | `e2e`, through the real menus and the question. With a moving bar in the window, 87 and 90 of 90 pictures from the camera were new ones (two runs). One picture at 1920x1080 was looked at. |
| 2. Switch the source while sending | Pass | `e2e`: window, monitor and window again, each there within 0.1 s, on the same TCP connection. |
| 3. Stop sending | Pass | `e2e`: black at once, and the receiver's menu says *Black: test-sender stopped sending.* |
| 4. Restart | Pass | `e2e`: the sender was killed while it was connected and started again. It offers *Send to*, has no connection, and the receiver waits. |
| 5. `bun run check` and `bun run e2e` | Pass | As above. |

Also shown:

- **Both at once.** Each copy sent its own window and showed the other's, in 60 pictures in a row. Neither sent on what it got.
- **The protocol.** Every sample that a sender may get ends as [protocol.md](../protocol.md) asks. A machine that is not the owner's gets no byte.
- **A break.** The receiver was killed and started again. The picture came back with nothing pressed on the sender.
- **Only while it is used.** With no app on the receiver's camera, no frame goes out and the capture is released.
- **Encoders.** The GPU of this PC takes 5 to 7 ms for a picture, Windows' own encoder 1 to 3 ms of a simple test picture. Both keep to the bit rate and follow a lower one.
- **A slow link,** made by a test: pictures are usually under 2 ms old when they are sent, at worst 1.1 s when everything changes at once.
- **The real private network.** *Send to* listed the owner's other computers. None was connected to.

Not tested here, but [since then](2026-12-25-every-way-between-real-computers.md): sending from this PC to a second computer, whether a Mac or another PC. Not tested: a relay, lost packets and real sleep; the tray icon and the notifications as they appear in the tray (the program contains the second icon, but nobody looked at it there); the cost while sending; the delay from window to camera.
