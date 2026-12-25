# Receive from my machines: Try it results, 2026-12-24

Done with the test copy and the test sender, both on one PC, over 127.0.0.1. The owner's running DeskCam kept its process throughout, and the camera DLL is byte for byte the installed one, so no new setup is needed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Receive off | Pass | At first start, after Receive was switched off, and after a restart with it on: the connection is refused. |
| 2. Receive on, allow the sender | Pass | Black while the question was open. After Allow, the camera showed the drawing: 94 to 140 ms. The bar was in 60 places in 60 frames. Both sizes. A received frame and the question window were looked at. |
| 3. Stop the sender | Pass | Killed: black in the next frame or two, *"The connection to test-sender was lost."* Stopped by itself: *"test-sender stopped sending."* Read from the real tray menu. |
| 4. Bad samples | Pass | All 41 against the receiver, each closed with the reason the protocol asks for; 6 of them against the app, which stayed and then showed a good sender. |

Also shown in the app: a machine is asked about once, a refused one not again until the next time, *Remove* closes it, direct and relayed (with a stand-in for the private network).

With the real private network (version 1.106.3 of its program): the receiver listened only on the address in the private network, and refused a connection from this PC itself without a byte. The identity check let the owner's three other machines through to the question.

Cost while receiving 1920x1080 at 30 frames a second: 17 % of one core, decoding without the GPU. 0.00 % while no app uses the camera.

Found by the tests: Windows' decoder sometimes gives a picture a moment late, so the last change before a still picture could stay unseen. DeskCam now fetches it as soon as it is ready.

With `bun run try:receive`'s test copy, which uses the real private network: nothing listens until Receive is on, then only the address in the private network does, and a connection from this PC itself is refused. The real Mac's picture is [below](2026-12-24-from-the-real-mac-to-the-pc.md).

Found by reading the Mac's sender: after a break in the network it can be back before the PC has noticed. The PC then said that it was busy, and the Mac switched sending off. Now the new connection of the same machine takes the place of the old one; the protocol says so too.

**Not tested:** a real relayed link and a real loss of the network; sleep and wake of the PC (only the receiver's part of it); a machine of another user of the private network (only by the samples).
