# The first real Mac-to-PC run, Mac side: Try it results, 2026-12-24

The real `build/DeskCam.app` on the Mac (M3 Ultra) sent to PRINCE-Desktop over the private network on the home network. The source was a small moving test window, picked with the picker of macOS; everything was chosen in the real menu.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Send to the PC | Pass | The menu said *Sending to prince-desktop - direct*. The PC's side reported 60 s at 30.0 frames a second. |
| 2. Stop sending | Pass | The PC got reason 1 (switched off) and the end of the connection. The menu had *Send to* again. What the PC then showed is in its own results. |
| 3. The Mac app killed for 20 seconds | Pass | It started with sending off, as it should. After the window and the PC were chosen again by hand, the first answer was WELCOME, without a question. |

| | Run 1 | Run 2, before the kill | Run 2, after it |
| --- | --- | --- | --- |
| Size, asked for by the PC | 1280x720 | 1920x1080 | 1920x1080 |
| Sent for | 60.5 s | 19.6 s | 21.7 s |
| Frames a second | 29.93 | 29.78 | 29.82 |
| Skipped frames | 4 of 1816 | 4 of 588 | 4 of 653 |
| DeskCam's processor time, of one core | 11 % | 13 % | 12 % |

- Frames were counted in the private network's own packet stream on the Mac, by the headers of the protocol. Skipped is what 30 a second would have given, less what was sent.
- In each run there was one gap over 50 ms, of 160 to 180 ms, and it accounts for the skipped frames. It always came right after the first frame; the cause was not looked for.
- The processor time includes the open preview and opening the menu once. In run 1 macOS's video encoder used about 3 % more, in a process of its own.
- The traffic was only about 0.1 Mbit/s, because the test window is black with one green bar. A busy picture was not tried.

Found by the run: in run 1 the title bar was in the picture on the PC. The test window had been made without the three round buttons, and macOS reports such a window exactly like one without a title bar, so DeskCam does not cut it. That is a limit of measuring without permissions (ADR 2), now also in the README and in `e2e`; the app was not changed. Run 2 used a window with the buttons. `e2e` now looks for a title bar in every picture that its receiver decodes, also after the capture has stopped and started again. Whether the bar was gone on the PC in run 2 was not seen from the Mac; that is for the PC's side to say.

Also found: `bun run check` crashed once, because a timer in the sender tests outlived its test. Fixed in the test; 14 runs after it passed.

Not tested: a relayed connection, a slow network, a Mac that sleeps while sending.
