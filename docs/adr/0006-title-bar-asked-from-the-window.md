# ADR 6: On Windows, the title bar is found by asking the window, and cut from our copy

Status: accepted, 2026-12-23. Written down afterwards, 2026-12-24, from the Task P1.SS1.SH1.T2, the README and the comments in the code. How the Mac does it is in [ADR 2](0002-mac-app-without-permissions.md).

## Decision

1. **Cut the captured picture, never the window.** The window on the desktop does not change.
2. **An ordinary window is cut to its client area**, as Windows gives it.
3. **A window that draws its own title bar is asked where it is**, with `WM_NCHITTEST`, the question Windows itself asks when a window is dragged. It is asked down some columns across its width.
4. **A window that gives no answer** is cut by the height of its caption buttons (`DWMWA_CAPTION_BUTTON_BOUNDS`).
5. **When in doubt, leave out a few lines of content** rather than show a strip of title bar.
6. **The camera DLL stays as it is.** The cut is made in the app, before the frame goes into the shared memory.

## Why

- **The hit test and not only the button height:** the Task asked for the button height "or better". An app's own bar can be taller than its buttons: 41 pixels in a browser and 35 in a chat app, where the buttons give 30.
- **Several columns, closer together beside the buttons:** tabs, a menu or a search box are not title parts, and a full tab strip still has a gap there.
- **A border that is only believed when the window stands still, and the largest cut while it changes:** a frame and the desktop are never read at the same moment. While a window is maximised, the newest frame may still show the shape before.
- **A time limit of 50 ms for each question:** the window may be busy, or run as administrator and not answer other programs.
- **The DLL untouched:** a change to it asks for the administrator again.

Turned down: the button height alone. It stays as the lower limit.

## Consequences

- An app that does not answer keeps the lower part of a tall bar. Seen with a system tool that runs as administrator and with one other app.
- A window with a normal style but no visible title bar, which does not say so, loses about 30 pixels of its content.
- Tabs in the title bar go with it.
- For less than half a second after a window is maximised, restored or moved to a monitor with another scale, a few lines of content may be missing.
- Display scales other than 100 % were only imitated. See [unfinished.md](../unfinished.md).
