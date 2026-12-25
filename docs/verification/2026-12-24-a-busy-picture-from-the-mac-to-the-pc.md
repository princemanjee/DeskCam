# A busy picture from the Mac to the PC: Try it results, 2026-12-24

Measured with `bun run measure` (see the README) between the Mac (M3 Ultra) and the PC, over the real private network, direct. A window with small scrolling text and a grainy moving picture, all of it changing at once every 5 seconds. A program read the camera *DeskCam test copy* on the PC and the Mac's clock in each picture. The two clocks were compared over ssh before and after, to within 0.3 ms.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Send a busy window | Pass | Numbers below; pictures of both sizes looked at: the small text is sharp, also in motion. |
| 2. Break the connection for ten seconds | Pass | The last picture stayed for 6 s, then black for 4.3 s, and the picture was back within 0.3 s of the network. Nothing was pressed. The break was made by a program on the Mac through which the connection ran, not by the real network. |

| 40 s each | 1280x720 | 1920x1080 |
| --- | --- | --- |
| Frames sent a second | 30.0 | 29.8 |
| New pictures a second on the camera | 29.7 | 29.4 |
| Bit rate | 3.6 to 4.0 Mbit/s | 6.0 to 6.6 Mbit/s |
| **Delay, from the window to the camera** | 51 ms, 95 % under 52, worst 69 | 56 ms, 95 % under 73, worst 140 |
| DeskCam on the Mac, of one core | 5 % | 6 % |
| macOS's video encoder, of one core | under 2 % | under 2 % |
| DeskCam on the PC, of one core | 15 % | 25 % |

- The delay is counted from the moment the window draws, and is 25 to 60 ms from run to run, because the Mac and the camera each count their own 30 pictures a second and fall together differently. For the same reason a picture is now and then shown twice and the next one left out: 27.5 to 29.8 new ones a second in the runs. The camera itself gave 30.0.
- At 1920x1080, three or four pictures are skipped when everything changes at once.

On a bad network, made by the same program on the Mac:

| | Delay, median | New pictures a second |
| --- | --- | --- |
| 3 Mbit/s, 40 ms each way, 1280x720, before the fix | 1661 ms | 6 |
| the same, after it | 96 ms | 17 |
| 8 Mbit/s, 40 ms each way, 1920x1080, after it | 102 ms | 21 |

A part of the 1661 ms was the program's own, which then held up to half a megabyte that a real network would not. With that corrected, the test in `bun run check` gives 1000 ms with the old rule and about 100 with the new one. On these links the picture still stands still for 0.4 to 0.7 s when everything changes at once, and the first second after connecting is poor (up to 1.4 s late), until the Mac knows the link.

Found and fixed, all on the Mac:

- **The gap of 160 to 180 ms after the first frame** was the first video encoder of the program: 0.2 s until it gives a picture, during which the ticks were lost. It now gets ready while the connection is made: at most 35 ms between the first 20 pictures (232 before).
- **On a slow link** the Mac went on encoding for a fast one and only left pictures out. It now measures what the link carries and stays under it.
- **After a break, or when an app opened the camera again,** the first picture was that of before the pause, 5.6 s old in the run. Now it is black until the new one is there.

Nothing was found to change in the Windows app.

Sleep was only pretended: each app got the message that the system sends. The other side was told, showed black or stopped, and the picture was back about 1 s after waking.

Not tested: a real loss of the network, a real relay, lost packets, real sleep, and the camera in a call app. `measure` picks the window and the PC by itself; the picker of macOS was not used in these runs, and the menu only in `e2e`.
