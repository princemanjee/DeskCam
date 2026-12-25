# The Mac sends its picture: Try it results, 2026-12-24

Same Mac, version 1.106.3 of the private network's program. The other machine was a test receiver on this Mac, with made-up answers from the private network: **no picture has been sent to a second computer yet**. `bun run check`: 51 Swift and 92 TypeScript tests pass. `bun run e2e`: all 55 checks pass, 27 of them about sending.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Send to the test receiver | Pass | By hand with `bun run try:send`'s program: the moving test window picked with the picker of macOS, the receiver chosen in the real menu, two pictures of the receiver's window looked at. In `e2e` the moving bar is followed in the decoded frames. |
| 2. Stop sending | Pass | In the real menu. The receiver got reason 1 and the end of the connection, and nothing after it. |
| 3. A machine that is not the owner's is not offered | Pass | `e2e`: another user's, a tagged, a shared machine and a phone are not in the menu. `build/DeskCam.app` with the real private network lists the owner's three computers, the one that is off in grey; there was no foreign machine on that network to leave out. |
| 4. Restart | Pass | `e2e` quits while sending and starts again with the same settings and receiver: nothing connects. The real app has no connection after a start. |

Also done in the real app: sending to a real PC where nothing listened. Sending switched itself off, and the menu says that the PC refused, is off or does not have Receive on.

Measured on this Mac alone: 30 frames a second; 6 ms from drawing a frame to its decoded picture, 8 ms at worst. That leaves out the network, the capture before and the camera after.

Found by the tests:

- Stop sending while the Mac slept did not hold: waking switched sending on again. Fixed.
- With only the 256 KB send buffer as the limit, about 300 KB of late pictures waited in it when the network stood still. The sender now looks at what is in the buffer and skips above 64 KB.
- Two programs that capture at the same moment make macOS interrupt both, so the parts of `e2e` run one after the other.

Not tested: a second computer, a relayed or slow real network, real sleep and waking (only the calls that they lead to), and what sending costs in processor time.
