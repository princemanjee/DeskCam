# From the real Mac to the PC, 2026-12-24

The Mac app on the Mac (M3 Ultra) sent its moving test window (a green bar) to the test copy on the PC (`bun run try:receive`), over the real private network: a direct link, 1 ms. 1280x720. A program held the camera *DeskCam test copy* open and looked at every frame. One run of a minute.

| What | Result |
| --- | --- |
| First contact | The PC asked about the Mac by its name in the private network. The first picture was on the camera 0.2 s after Allow was pressed. |
| Frames | 30.0 a second for 60 s: 1810 camera frames, never the same picture twice in a row, 29 to 31 new ones in each second. |
| Delay | **Not measured**: it needs the Mac's clock at the same moment. How much it varies was: within about 17 ms to either side, and the same at the end as at the start, so no delay builds up. |
| Menu | *Receiving from macstudios-mac-studio (direct)* |
| Stop sending on the Mac | Black, and the menu says *macstudios-mac-studio stopped sending.* The PC went on waiting. |

One picture of that run, as an app on the PC got it: [mac-to-pc.png](../mac-to-pc.png). The bar, its colour and the edges are right. The window's title bar is in it; whether *Hide title bar* was on at the Mac is not known here.

Not tried in this run: 1920x1080, a break in the network, sleep of either machine.
