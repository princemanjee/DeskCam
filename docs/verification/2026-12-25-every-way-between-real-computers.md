# Every way between real computers: Try it results, 2026-12-25

Measured with `bun run measure` (see the README), which now runs every way. Three computers of the owner: the PC (Windows 11 build 26300), a laptop with the same Windows, and the Mac (M3 Ultra, macOS 27.2.1), over the real private network, always on a direct link. The PC and the Mac are on the home network. The laptop was somewhere else, on the internet: about 30 ms there and back with jumps to 110, about 10 Mbit/s to it and 5 from it.

The apps were test copies with settings of their own. On Windows the source, *Send to* and Receive were chosen in the real windows and menus, and so was Receive on the Mac. The Mac's source and the machine it sends to were set by the test program. The owner's DeskCam kept its process on the PC and the Mac. On the PC it has Receive on and so holds port 47653, so all runs between two computers used test port 47655 on both ends. The protocol was not changed.

A busy window (small scrolling text and a grainy moving picture, all of it changing at once every 5 seconds) was sent for a minute in each run. It shows the clock of the computer that sends, and the two clocks were compared over ssh, to within 1 ms between the PC and the Mac and to within 15 ms with the laptop.

| Way | Size | New pictures a second | Delay: median | 95 % under | Worst |
| --- | --- | --- | --- | --- | --- |
| Mac to Windows | 1280x720 | 27.1 | 60 ms | 89 ms | 665 ms |
| Mac to Windows | 1920x1080 | 29.3 | 58 ms | 75 ms | 174 ms |
| Windows to Mac | 1280x720 | 28.4 | 43 ms | 62 ms | 375 ms |
| Windows to Mac | 1920x1080 | 29.9 | 58 ms | 69 ms | 404 ms |
| Windows (PC) to Windows (laptop), over the internet | 1280x720 | 27.9 | 68 ms | 141 ms | 815 ms |
| Windows (laptop) to Windows (PC), over the internet | 1280x720 | 28.8 | 72 ms | 81 ms | 287 ms |
| Mac to Mac, **two copies on one Mac**, over 127.0.0.1 with made-up answers from the private network | 1280x720 | 30.0 | 24 ms | 40 ms | 156 ms |

The delay ends where the picture arrives: on the PC in the camera *DeskCam test copy*, as a call app reads it; on the Mac when the picture is handed to the preview, so without the time to draw it; on the laptop in the memory that the camera reads.

| Try it | Result | How it was shown |
| --- | --- | --- |
| 1. Each way that two real machines can show runs for a minute at about 30 pictures a second | Pass between the PC and the Mac and between the PCs, 27 to 30 a second | The table. Received pictures were looked at for Mac to Windows, Windows to Mac and PC to laptop: whole, sharp, without a title bar. |
| 2. No page or guide says that a machine cannot send or receive | Pass | The product page and its table, the guides, README, `about.md`, both About dialogs and the menu drawings were corrected. `scripts/directions.test.ts` keeps it so. |
| 3. `bun run check` | Pass | On the PC 105 C++ tests, on the Mac 111 Swift tests, and 106 others on both. `bun run e2e` on the PC: 19 pass. On the Mac it was not run, as the app there changed only in the words of About. |

**Both at once.** For a minute both computers sent their own window and showed the other one's, at 1280x720:

| | Got from the other | Delay: median |
| --- | --- | --- |
| PC, with the Mac | 29.7 a second | 50 ms |
| Mac, with the PC | 29.9 a second | 32 ms |
| PC, with the laptop (calm window) | 29.6 a second | 69 ms |
| Laptop, with the PC (calm window) | 29.8 a second | 64 ms |

No picture came back to the computer that sent it: the clocks of the three are about a second apart, so a picture of one's own would have shown a time that does not fit. None did.

- **The question** came once for each new computer and was answered with *Allow* by the test program. Receive and Send were off at each start.
- **The laptop** was never set up for DeskCam's camera, and nothing was installed there. Its test copy ran with `--no-camera`, and the test program read the memory that the camera would read, every 8 ms. Read 30 times a second, as the camera does, 23.6 and 26.0 of the pictures a second were new in two earlier runs with the busy window, and 25.3 with a calm one: over the internet two pictures often arrive close together, and the camera shows only the newer one.
- **A calm window**, in which only the clock moves, gave 28.6 a second from the PC to the laptop, at 65 ms.
- **When everything changes at once,** a few pictures are left out: at 1920x1080 a pause of 110 to 170 ms every 5 seconds, over the internet 100 to 480 ms.
- **Cost** of receiving, of one core: 11 to 21 % on the PC, 4 to 5 % on the Mac, 21 % on the laptop. Of sending: 5 to 10 % on the Mac.

Found on the way: the test copy that uses the real private network sent to port 47654 instead of 47653. Fixed; the normal DeskCam never did.

The laptop's test files and settings were removed afterwards.

Not tested: two Macs, 1920x1080 with the laptop, two PCs on one network, a relayed link, and the received pictures in a call app. macOS refuses to record the screen for a program started over ssh, so the Mac's sending runs were started in a terminal there that the owner had allowed to record.
