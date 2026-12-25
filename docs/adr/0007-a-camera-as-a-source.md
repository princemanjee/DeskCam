# ADR 7: A camera is a third kind of source, open only while its picture is needed

Status: accepted, 2026-12-24. Built on the Mac and, 2026-12-25, on Windows. What it does: [spec](../spec.md).

## Decision

1. **The same path as a window.** A camera delivers a picture; the scaling, black bars and outputs that exist do the rest. The camera DLL and the protocol do not change.
2. **Windows: Media Foundation's Source Reader. Mac: AVFoundation.**
3. **The Mac asks for the camera permission when a camera is chosen.** ADR 2 stays true for windows and monitors.
4. **Our own camera is left out by its name.**

## Why

| Choice | Reason |
| --- | --- |
| Cameras last in the Windows list, a submenu on the Mac | The Windows list is ours. On the Mac, Apple's picker shows windows and monitors, and DeskCam has no list of its own. |
| Left out by name | DeskCam showing itself is a loop. Windows adds a suffix to the name, and our tests already find the test copy by how its name begins. |
| Unplugged clears the source on Windows | A closed window does the same. A camera must not go on air again by itself. |
| Retry on Windows | The engine already retries a failed capture. The other app may let go during the call. |
| "Another app *may* be using it" | No source was found that ties one error code to a busy camera. |
| 30 a second before size | DeskCam makes 30 frames a second, and a call shows movement. |
| Bars, not cropping | Windows and monitors are shown whole too. |
| Not mirrored | Others would read text backwards. The preview shows what they get. |
| Stricter on the Mac than for a window | A window is captured until *Stop*, also with the preview closed. A camera light that stays on for nobody is not acceptable. |
| No shared camera mode on Windows | It needs build 26100, and DeskCam supports 22000. It also cannot choose the format. |

## For the builder: Windows

- `Source` gets a third identity, the symbolic link. `SameAs` compares it, and `ListSources` adds the cameras.
- A camera capture offers `Poll`, `Texture` and `Picture` like `Capture`, so `Tick` and the picker stay nearly as they are. `Picture` is the whole texture.
- Ask the Source Reader for RGB32 at the camera's own size, with advanced video processing on. Copy it to a BGRA texture for `Renderer`. Respect the sign of the stride, and set alpha to 255.
- Open, read and close on a thread of its own. Call `Shutdown` on the media source when done.
- A failed open is a state, not an exception: an exception in `Tick` drops the writer, and the old picture can stay for up to 2 seconds.
- `Exists` runs at every tick, so for a camera it only reads a flag. After a device removal message or a read error, list the cameras again; the camera is gone if its link is missing.
- The app must link `mfreadwrite` and `mf`. `capture_tests` compiles `sources.cpp` too and links no Media Foundation library yet, so it needs those for the camera list. It also calls `ListSources` without `MFStartup`: a failed camera list must be an empty one.

Built otherwise than first written here:

- `Source` holds the `Camera` itself, one shared object for each link, and `SameAs` compares the links. Whoever shows it holds a `CameraUser`, and the thread that opens, reads and closes lives only while there is one, plus half a second. So the preview hands the open camera to the running picture.
- **Which row is the top one** comes from the buffer (`IMF2DBuffer::Lock2D`), not from the stride of the media type. The two disagreed here, and the picture was upside down. The stride of the type is used only for a buffer that is not a 2D one.
- The rules for opening, trying again and closing are in `camera.cpp` and know no Media Foundation, so their tests use a made-up device. `cameras.cpp` is the real one.

## For the builder: Mac

- `Info.plist` needs `NSCameraUsageDescription`: *DeskCam shows the camera you choose as its picture.*
- Find cameras with a `DiscoverySession` for video: built-in wide angle, external and Continuity Camera.
- Check `authorizationStatus` at every choice. Call `requestAccess` only for `notDetermined`.
- Deliver 32BGRA as a `SourcePicture` whose content is the whole buffer, both scales 1, title bar 0.
- `startRunning` blocks: keep the session on its own queue. Set the format there, and keep the device locked until the session runs, or macOS may change the format.
- Switch `automaticallyAdjustsVideoMirroring` off, then `isVideoMirrored` off, where mirroring is supported.
- `follow()`: for a camera, wanted means that the preview is shown and not minimised, or `status.wanted` is set. `pause()` does nothing for a camera.
- Built otherwise than first written here: `engine.choose` gets `isWanted` with the camera and comes before the preview is shown. The other way round, the camera of before could go on for a moment.
- Lost: `wasDisconnectedNotification` and `runtimeErrorNotification`, and `isConnected` to tell the two apart.
- The code: `SystemCameras.swift` (AVFoundation), `CameraCapture.swift` (the way into the feed, and the 5 seconds), `CameraMenu.swift` (the list and the permission), `CameraFormat.swift` (the rules for the format).

## Tests without a real camera

- Mac: give `Engine` its list of cameras, permission and capture from outside, with a made-up camera in tests. No test may call AVFoundation's camera functions: macOS may count the request as the terminal's.
- Windows: a virtual camera from our own installed DLL, with a name that does not begin with `DeskCam` and a SID of its own, fed through `FrameWriter`. Its SID is `S-1-2-0` (everybody signed in at this PC), because the second test copy has `S-1-5-4`. This works.

## Consequences

- An ad hoc signature changes with every build, so macOS may ask again after an update.
- If the app is ever notarised, it needs the hardened runtime and with it the camera entitlement.
- A camera picture is never still, so sending one costs more than a still window. The limits for slow links already apply.
- Another program's virtual camera is offered. If it shows DeskCam, there is a loop that DeskCam cannot see.

## Sources

What the sources say:

- [Listing cameras, name and symbolic link, `Shutdown`](https://learn.microsoft.com/en-us/windows/win32/medfound/audio-video-capture-in-media-foundation)
- [Device removal messages](https://learn.microsoft.com/en-us/windows/win32/medfound/handling-video-device-loss)
- [One controlling user of a camera at a time; sharing from build 26100, without choosing the format](https://learn.microsoft.com/en-us/windows/win32/medfound/mf-devsource-attribute-frameserver-share-mode)
- [`E_ACCESSDENIED` when the privacy setting is off](https://learn.microsoft.com/en-us/windows/apps/develop/camera/camera-privacy-setting)
- [Conversion to RGB32 in the Source Reader](https://learn.microsoft.com/en-us/windows/win32/medfound/mf-source-reader-enable-advanced-video-processing)
- [`requestAccess`: the usage text is required; creating a device input also asks](https://developer.apple.com/documentation/avfoundation/avcapturedevice/requestaccess(for:completionhandler:))
- [macOS can change the format after it was set](https://developer.apple.com/documentation/avfoundation/capture-device-formats)
- [`startRunning` blocks](https://developer.apple.com/documentation/avfoundation/avcapturesession/startrunning())
- [Mirroring can be automatic](https://developer.apple.com/documentation/avfoundation/avcaptureconnection/automaticallyadjustsvideomirroring)
- [`isConnected` never becomes true again](https://developer.apple.com/documentation/avfoundation/avcapturedevice/isconnected)
- [Camera entitlement under the hardened runtime](https://developer.apple.com/documentation/security/hardened-runtime)

Confirmed on macOS 27.2.1: listing cameras asks for no permission. It was tried with two virtual cameras, so that it lights nothing was not seen.

Confirmed on Windows 11 build 26300, with a virtual camera:

- Listing cameras takes up to 15 ms and opens none.
- Opening one waits until 5 seconds after it was plugged in. Later it takes about 15 ms.
- A second app is refused with `0xC00D3704`. Reading a camera that was unplugged fails with `0xC00D3EA2`.

Not confirmed, so try these first:

- That listing cameras lights nothing on a real camera, on either system.
- Which error Windows gives for a real busy camera, and whether macOS refuses one at all.
- That keeping the device locked until the session runs holds the format. Apple points to the lock but does not spell this out.
- That a phone used as a camera is listed. Apple's header `AVCaptureDevice.h` says that without the key `NSCameraUseContinuityCameraDeviceType` it counts as a built-in wide angle camera, which DeskCam looks for.
- That macOS asks again after each build. This comes from developer forum posts, not from a promise by Apple.
