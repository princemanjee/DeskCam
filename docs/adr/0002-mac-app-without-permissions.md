# ADR 2: DeskCam for the Mac is a Swift app that needs no permission, and has one way out for its frames

Status: accepted, 2026-12-24

## Decision

1. **A separate Swift app in `mac/`**, built with the command line tools (SwiftPM, no Xcode project).
2. **ScreenCaptureKit with the picker of macOS itself.** DeskCam has no list of windows of its own.
3. **`FrameSink` is the only way out for the picture.** `FrameFeed` sends finished 1280x720 or 1920x1080 frames (NV12, BT.709, IOSurface memory) at a steady 30 a second to every sink. The preview is one. The sender to another machine (`FeedSender`) is the second. A camera extension would be a third.
4. **The title bar is measured from the system's sharing button.** While a window is captured, macOS puts a 66x20 button over its three round buttons (close, minimise and enlarge). The window server gives its place without any permission. Twice the distance from the top of the window to its centre is the height of the bar.
5. **No other capture tool and no commercial system for video over a network**, in any form.

## Why

**The picker needs no permission.** The user's pick is the consent. macOS did not ask for screen recording, and an app that it has not been granted to can still show what was picked. So there is also nothing to lose at the next build, and no certificate of our own is needed: the app is signed ad hoc.

**The sharing button over Accessibility.** Accessibility gives the place of the close button in every app, but it is a second, far-reaching permission, and macOS ties it to one exact build of an unsigned app. The sharing button gave the same height in all apps that use the standard title bar. It is not a documented interface: if macOS changes its size, the title bar stays visible until `titleBarHeight` is adapted.

**Cropped by us, not by ScreenCaptureKit.** Every captured surface says where the window is in it and at which scale. Cutting it afterwards is right for that very frame, also while the window is being resized. A crop set on the stream would be late.

## Consequences

- An app that places its close button itself gets the sharing button at the standard place. Only 32 points are cut, and the rest of its bar stays.
- A window with a title bar but without those three buttons gets no visible sharing button, exactly like a window without a title bar. The window server does not tell the two apart, so neither is cut: a bar that stays is better than content that is lost.
- In full screen the title bar is a window of its own, above the content, so nothing is cut. When the window leaves full screen, the last picture stays until the sharing button is back and the bar can be measured.
- While something is captured, macOS shows a "currently sharing" panel instead of the picker. DeskCam therefore pauses the capture while the picker is open; the frames go on with the last picture.
- Sheets and pop-ups of the window are not in the picture, as on Windows.
- macOS 15.2 or later. Tried on macOS 27.2.1 only.

## What a camera named DeskCam will need

Not built, bought or tried. The sources are in the design of P1.SS1.SH1.T3.

| Need | State |
| --- | --- |
| The paid membership for Mac developers, 99 USD a year | Not bought. Needed for the System Extension entitlement and for a Developer ID certificate. Check its capability table before paying: whether a free account can do it was not confirmed at the source. |
| A camera extension (CoreMediaIO, `CMIOExtension*`) inside `DeskCam.app/Contents/Library/SystemExtensions`, with its own bundle identifier | To write. The headers are in the command line tools. No confirmed recipe was found for building one without Xcode. |
| App and extension signed with the same team, with matching entitlements and a shared app group, and notarised | Needs the membership |
| DeskCam in `/Applications`, and an administrator's approval in System Settings, once | To do by the owner at first start |
| A `FrameSink` that passes each frame to the extension's sink stream | To write. The frames are already in the form it takes: IOSurface memory, NV12, host clock times. |

Turning off System Integrity Protection would avoid the signing, but it weakens the whole Mac and is not a way we take.
