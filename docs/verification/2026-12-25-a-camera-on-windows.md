# A camera on Windows: Try it results, 2026-12-25

Windows 11 build 26300. **No real camera was opened.** This PC has some, but they are the owner's, and the Task says not to open them. The installed camera in the tests is one of the project's own: a virtual camera from the same DLL as DeskCam's, with another name. Windows lists it, opens it and refuses a second app as with any other. Everything ran with the test copy; the owner's running DeskCam was not touched. The camera DLL is byte for byte the installed one, so no new setup is needed.

`bun run check`: 128 C++ tests and 106 others pass, 12 of the C++ ones about when a camera goes on and off and 11 about its format and name. `bun run e2e`: 10 capture tests and 24 others pass, 5 of them about cameras. All of it ran with `main` merged in.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Pick a camera: the preview, then the camera DeskCam, show it | Pass, with the test camera | `e2e`: four colours, each in its own corner, so a mirrored or turned picture would be seen. A 640x480 camera is whole, with black bars, in both sizes. Pictures of the picker were looked at. |
| 2. Change to a window and back while an app reads the picture | Pass, with the test camera | `e2e`: the same open stream went on. The window was in the first picture read after it was chosen, and the camera again within 50 ms. The test camera went off in between. |
| 3. Take the camera away | Pass, with the test camera | `e2e`: black, *The camera was unplugged* accepted by Windows as a notification, and the menu says *No source*. Plugged in again, it stays black until it is chosen. |
| 4. DeskCam itself is not in the list | Pass | `e2e`: with the test copy's camera there. The rule for the names has a unit test. |
| 5. Its light goes out when nothing uses the picture | Pass, by whether anybody takes the test camera's pictures | `e2e`: off while it is only listed, after the picker closes, while DeskCam's camera is not read, and 2.6 s after an app stopped reading. |

Also shown:

- **The preview and an app at once** share one open camera. Opening and closing the preview left no wrong picture in the app.
- **Another app has the camera:** black, and *... gives no picture. Another app may be using it.* in the menu and the preview, with one notification. When the other app closed, the picture came by itself.
- **Sent to another machine,** and off when nobody uses the camera there. Also off while DeskCam only receives.
- **The open picker** gets a camera that is plugged in, and loses one that is taken away, without a click.
- **Only by a made-up device in `bun run check`:** a refusal by Windows' privacy settings, a camera that falls silent, one that hangs while it opens, and the change of format with the frame size.

Found by the tests:

- The first picture was upside down. The media type said that the bottom row comes first, and the buffer had the top row first. DeskCam now goes by the buffer.
- Windows holds a camera back until 5 s after it was plugged in. A limit of 5 s for the first picture would have called such a camera broken, so opening has a limit of its own, 10 s.

Not tested: opening a real camera, its real light and formats (compressed ones among them), a real unplugging, Windows' real refusal, and what it costs in processor time.

To try it with a real camera: `bun run build`, start `build\DeskCam.exe --test-copy`, and click a line that begins with **Camera:**.
