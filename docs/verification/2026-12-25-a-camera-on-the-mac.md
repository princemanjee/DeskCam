# A camera on the Mac: Try it results, 2026-12-25

Mac with an M3 Ultra, macOS 27.2.1. **No real camera was used, and macOS's real question for the permission was never shown.** This Mac has no camera, only two virtual ones of other programs, and using them needs a permission that only the owner can give. The steps ran in the real app in the test program, with its real menu, preview, encoder and connection. The cameras, and the answer to the question, were made up. `bun run check`: 111 Swift and 104 other tests pass, 25 of the Swift ones about cameras. `bun run e2e`: all 147 checks, with `main` merged in.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Pick a camera: the preview shows it | Pass, with a made-up camera | `e2e --camera`: chosen in the menu, the preview opens, and its bar was seen moving in single pictures of the screen. A 640x480 picture is whole, with black bars. Pictures of the preview were looked at. |
| 2. Send it to a test receiver | Pass, with a made-up camera | `e2e --camera`: it arrives, 30 frames in a second. The receiver sets the size, and switches the camera off and on. With the preview closed the camera stays on for the receiver. |
| 3. Refuse the permission | Pass, with a made-up answer | `e2e --camera`: the real captured window stays, no camera goes on, and the menu and the preview say how to allow it. A window can be chosen as before. Allowed later, the camera comes without another question. |
| 4. Take it away | Pass, with a made-up camera | `e2e --camera`: black here and at the receiver, *The camera was unplugged. Choose another source.*, frames and connection go on. |

Also shown:

- **Nobody looks, no camera:** minimised or closed, the preview switches the camera off, also when DeskCam does not send. A new choice with the preview closed does not switch the camera of before on again.
- **No picture:** a camera that never gives one, or stops, has failed after its time (5 seconds; 0.4 in the tests). *Stop* and *Start* try it again.
- **The format:** a test for each rule of the spec, on made-up lists of formats.
- **The real list of cameras,** with DeskCam's own code in a small app of its own: 101 ms the first time, and macOS still said *not asked* afterwards. Opening a camera without the permission ended with *gives no picture*, and asked nothing.

Found on the way: the message in the preview could not be read over a bright picture. It now has a dark background, and uses up to three lines.

Not tested: opening a real camera, its real formats, mirroring, a real unplugging, a camera that another app uses, a phone as a camera, macOS's own question, and whether macOS asks again after each build.

To try it with a real camera: `bun run build`, open `build/DeskCam.app`, **Choose camera**, click one, and answer macOS.
