# The camera device on Linux: Try it results, 2026-12-25

L3 of [linux-spec.md](../linux-spec.md). There is no Linux app yet: a small test program held the camera. Done with `bun run linux:e2e` on the Mac (M3 Ultra), in a virtual machine with Ubuntu 26.04 (kernel 7.0, ARM) and `v4l2loopback` 0.15.3, compiled there. The reader takes its pictures as a call app does.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. A program reads 30 pictures a second from *DeskCam* | Pass | 30.0 a second over 5 s, in both sizes. Each picture was another than the one before, at most 44 ms apart. |
| 2. Kill the writer | Pass | Black 1.00 to 1.06 s after the kill, in both sizes and in every run, and it stays black. No green picture in between. |
| 3. Nobody reads | Pass | The kernel's own count of the bytes that the writer wrote did not move for 3 s, before and after an app read. While one read, it grew by 30 pictures a second. |

Also shown there:

- The camera is found by its name: as number 60, and as number 51 behind a device of another program. Without the module, and with only a device of another program, DeskCam says so.
- Call apps see a camera only while DeskCam holds it. It says its size, BT.709 and 30 a second.
- An app that starts to read has the live picture after 4 ms. A second app is refused. An app that is killed no longer counts as reading.
- The size changes only while nobody reads. Quit leaves black at once.
- After a crash, a new start goes on for an app that still reads, in the size that this app has.
- **The test for the crash can fail:** with the prepared black picture taken out of the code, the picture after the kill was not black, and two tests failed.
- An interrupted run deletes its virtual machine too.

The picture itself is tested in the container (`bun run linux:check`), on ARM and, once, on x86-64, which the Mac imitates: red, green, blue, yellow, cyan, magenta, white, black and grey as BT.709 has them, bars and edges to the pixel, sizes down to one pixel. Where a large picture is made much smaller, a colour may be one level of 255 too dark. One picture takes 1.6 to 4 ms from sources up to 1920x1080, and up to 17 ms from 4096x2160, on one core of this Mac.

Found by the tests, and now in the spec:

- The library's scaler for whole pixels left out two columns of three when it made a 3840x2160 picture into 1280x720. Thin lines would have vanished.
- Its function that splits the colours ended the program at some widths.

`bun run check` passes on the Mac with `main` merged in: 111 Swift and 104 other tests.

Not shown: a real Linux computer; the signed module, which is for x86-64 only; a call app or browser that reads the camera; the package that installs the module and its options (the virtual machine sets the same options itself); that the logged-in user of a desktop may open the camera, because here the user was put into the group `video`; a computer that sleeps; anything on Windows, where nothing of this is built.
