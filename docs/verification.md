# DeskCam v1: Try it results, 2026-12-23

`bun run check`: 24 tests pass. `bun run e2e`: 4 tests pass. The end-to-end test presses DeskCam's real controls by window message and reads the real camera with a Media Foundation source reader.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Pick a window | Pass | Picker driven by script, with a text editor's window and with the test window. The tray menu itself was not opened by hand. |
| 2. Live picture, follows the window | Pass | Windows Camera app showed a text editor (screenshot looked at). Moving, resizing and black bars were measured in Media Foundation frames of the coloured test window. |
| 3. Switch to a monitor without restart | Pass | Same open stream: the monitor picture arrived after 78 ms, and the window again after 110 ms. Also done with the Camera app left open. |
| 4. A call app | Pass, in one call app | Seen working by the owner, who did not say in which app. A browser (`getUserMedia`, 30 fps) and a DirectShow reader (30 fps) both show the picture. |
| 5. Quit | Pass | No DeskCam process and no DeskCam camera after Quit, and also after the process is killed. |

Cost on the owner's PC: 0.00 % of one core with nobody watching, 3.65 % while streaming a 4096x2160 monitor at 1280x720.

# Hide title bar: Try it results, 2026-12-23

Done beside the owner's running DeskCam, which kept its process throughout. The camera DLL is byte for byte the installed one, so no new setup is needed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Pick a text editor | Pass | A real text editor through the capture code of the camera and preview (picture looked at): starts at its menu. |
| 2. Maximise and resize | Pass | The text editor and a browser: normal, resized, maximised, and both on a second monitor. Coloured test windows: every edge checked to the pixel in each state on all 7 monitors, and no strip in about 900 frames of live resizing, moving, maximising and restoring. |
| 3. A browser or a chat app | Pass | Both looked at: the browser's tab strip (41 px) and the chat app's bar (35 px) are gone. |
| 4. Turn Hide title bar off | Pass | Menu command sent to the test copy, real camera read: the whole window is back at once, and the choice is kept after a restart. |

Not tested on real hardware: a display scale other than 100 %, as all 7 monitors are at 100 %. The heights are measured from the window, not assumed. A test window that changes its caption height and size at once, as at 125, 150 and 200 %, is followed to the pixel. The arithmetic for old apps that Windows stretches is covered only by a unit test.

# DeskCam for the Mac: Try it results, 2026-12-24

Mac Studio, macOS 27.2.1, one 1920x1080 monitor. `bun run check`: 21 tests pass. `bun run e2e`: all pass. The steps below were done in the real `build/DeskCam.app`, with its real menu and Apple's picker, on a coloured test window; pictures of the preview were looked at.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Start | Pass | Icon in the menu bar; menu read. |
| 2. Pick a window | Pass | The preview starts at the first row of content. macOS asked for no permission. A freshly opened app was checked to have none. |
| 3. Move, resize, cover | Pass | Preview looked at. In the end-to-end test, no title bar in any frame of a live resize, and the picture is whole when covered or mostly off the monitor. |
| 4. Pick a monitor | Pass | Chosen while the window was shown. The preview is not in the picture. |
| 5. Quit | Pass | No DeskCam process and no window left. |

Also done in the app: Hide title bar off and on, Stop, Start, cancelling a pick.

Title bars of the apps open on that Mac, through the real engine: five apps that come with macOS, a browser and the file manager among them, 52 points, and a text editor 32, all equal to what Accessibility reports. Two apps that place their own window buttons: 32 cut, where their own bars are 44 and 48, so a strip stays.

Cost while showing the 1920x1080 monitor at 1280x720 with the preview open: about 6 % of one core, 290 MB.

Found by the Try it, not by the tests: with a window already shown, *Choose* opened macOS's "currently sharing" panel instead of the picker. Fixed by pausing the capture while picking. The tests build their sources without the picker, so they could not see it.

Not tested: a Retina monitor (only the arithmetic, by unit test), more than one monitor, a full-screen window in the app (its rectangles were measured and are in a unit test), macOS versions before 27.2.1.

# Protocol for sending the picture between machines: Try it results, 2026-12-24

A document, samples and their test. No app sends or receives yet, so nothing here was tried between two machines.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. A stranger could build either side | Not tested | Judged by its author only. The test's reader was written from the same rules and gives the expected text for all 81 samples. |
| 2. `bun run check` reads every sample | Pass | On Windows, and the samples also from a fresh clone with `core.autocrlf=true`. |
| 3. Change one byte in a sample | Pass | One random bit changed in each of the 162 sample files in turn, bad ones too: the test failed every time. |

- The pictures in the good samples were decoded with a separate video tool: right size, BT.709 video range, one flat grey, no error.
- The H.264 rules were held against real streams in both sizes from four encoders: that of Media Foundation, those of two makes of graphics card, and one in software. All pass, except the second key frame of one graphics card, which has no SPS and PPS; the document tells the sender to add them. VideoToolbox on the Mac was not tried.
- The identity fields were read from the real `tailscale` 1.106.3 on Windows. A tagged machine, a shared one and one of another user were not there to look at; their samples follow Tailscale's source.

# The Mac sends its picture: Try it results, 2026-12-24

Same Mac, Tailscale 1.106.3. The other machine was a test receiver on this Mac, with made-up answers from Tailscale: **no picture has been sent to a second computer yet**. `bun run check`: 51 Swift and 92 TypeScript tests pass. `bun run e2e`: all 55 checks pass, 27 of them about sending.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Send to the test receiver | Pass | By hand with `bun run try:send`'s program: the moving test window picked with Apple's picker, the receiver chosen in the real menu, two pictures of the receiver's window looked at. In `e2e` the moving bar is followed in the decoded frames. |
| 2. Stop sending | Pass | In the real menu. The receiver got reason 1 and the end of the connection, and nothing after it. |
| 3. A machine that is not the owner's is not offered | Pass | `e2e`: another user's, a tagged, a shared machine and a phone are not in the menu. `build/DeskCam.app` with the real Tailscale lists the owner's three computers, the one that is off in grey; there was no foreign machine on that network to leave out. |
| 4. Restart | Pass | `e2e` quits while sending and starts again with the same settings and receiver: nothing connects. The real app has no connection after a start. |

Also done in the real app: sending to a real PC where nothing listened. Sending switched itself off, and the menu says that the PC refused, is off or does not have Receive on.

Measured on this Mac alone: 30 frames a second; 6 ms from drawing a frame to its decoded picture, 8 ms at worst. That leaves out the network, the capture before and the camera after.

Found by the tests:

- Stop sending while the Mac slept did not hold: waking switched sending on again. Fixed.
- With only the 256 KB send buffer as the limit, about 300 KB of late pictures waited in it when the network stood still. The sender now looks at what is in the buffer and skips above 64 KB.
- Two programs that capture at the same moment make macOS interrupt both, so the parts of `e2e` run one after the other.

Not tested: a second computer, a relayed or slow real network, real sleep and waking (only the calls that they lead to), and what sending costs in processor time.

# The first real Mac-to-PC run, Mac side: Try it results, 2026-12-24

The real `build/DeskCam.app` on the Mac Studio sent to PRINCE-Desktop over Tailscale on the home network. The source was a small moving test window, picked with Apple's picker; everything was chosen in the real menu.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Send to the PC | Pass | The menu said *Sending to prince-desktop - direct*. The PC's side reported 60 s at 30.0 frames a second. |
| 2. Stop sending | Pass | The PC got reason 1 (switched off) and the end of the connection. The menu had *Send to* again. What the PC then showed is in its own results. |
| 3. The Mac app killed for 20 seconds | Pass | It started with sending off, as it should. After the window and the PC were chosen again by hand, the first answer was WELCOME, without a question. |

| | Run 1 | Run 2, before the kill | Run 2, after it |
| --- | --- | --- | --- |
| Size, asked for by the PC | 1280x720 | 1920x1080 | 1920x1080 |
| Sent for | 60.5 s | 19.6 s | 21.7 s |
| Frames a second | 29.93 | 29.78 | 29.82 |
| Skipped frames | 4 of 1816 | 4 of 588 | 4 of 653 |
| DeskCam's processor time, of one core | 11 % | 13 % | 12 % |

- Frames were counted in Tailscale's own packet stream on the Mac, by the headers of the protocol. Skipped is what 30 a second would have given, less what was sent.
- In each run there was one gap over 50 ms, of 160 to 180 ms, and it accounts for the skipped frames. It always came right after the first frame; the cause was not looked for.
- The processor time includes the open preview and opening the menu once. In run 1 macOS's video encoder used about 3 % more, in a process of its own.
- The traffic was only about 0.1 Mbit/s, because the test window is black with one green bar. A busy picture was not tried.

Found by the run: in run 1 the title bar was in the picture on the PC. The test window had been made without the three round buttons, and macOS reports such a window exactly like one without a title bar, so DeskCam does not cut it. That is a limit of measuring without permissions (ADR 2), now also in the README and in `e2e`; the app was not changed. Run 2 used a window with the buttons. `e2e` now looks for a title bar in every picture that its receiver decodes, also after the capture has stopped and started again. Whether the bar was gone on the PC in run 2 was not seen from the Mac; that is for the PC's side to say.

Also found: `bun run check` crashed once, because a timer in the sender tests outlived its test. Fixed in the test; 14 runs after it passed.

Not tested: a relayed connection, a slow network, a Mac that sleeps while sending.

# Receive from my machines: Try it results, 2026-12-24

Done with the test copy and the test sender, both on one PC, over 127.0.0.1. The owner's running DeskCam kept its process throughout, and the camera DLL is byte for byte the installed one, so no new setup is needed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Receive off | Pass | At first start, after Receive was switched off, and after a restart with it on: the connection is refused. |
| 2. Receive on, allow the sender | Pass | Black while the question was open. After Allow, the camera showed the drawing: 94 to 140 ms. The bar was in 60 places in 60 frames. Both sizes. A received frame and the question window were looked at. |
| 3. Stop the sender | Pass | Killed: black in the next frame or two, *"The connection to test-sender was lost."* Stopped by itself: *"test-sender stopped sending."* Read from the real tray menu. |
| 4. Bad samples | Pass | All 41 against the receiver, each closed with the reason the protocol asks for; 6 of them against the app, which stayed and then showed a good sender. |

Also shown in the app: a machine is asked about once, a refused one not again until the next time, *Remove* closes it, direct and relayed (with a stand-in for Tailscale).

With the real Tailscale 1.106.3: the receiver listened only on the Tailscale address, and refused a connection from this PC itself without a byte. The identity check let the owner's three other machines through to the question.

Cost while receiving 1920x1080 at 30 frames a second: 17 % of one core, decoding without the GPU. 0.00 % while no app uses the camera.

Found by the tests: Windows' decoder sometimes gives a picture a moment late, so the last change before a still picture could stay unseen. DeskCam now fetches it as soon as it is ready.

With `bun run try:receive`'s test copy, which uses the real Tailscale: nothing listens until Receive is on, then only the Tailscale address does, and a connection from this PC itself is refused. The real Mac's picture is [below](#from-the-real-mac-to-the-pc-2026-12-24).

Found by reading the Mac's sender: after a break in the network it can be back before the PC has noticed. The PC then said that it was busy, and the Mac switched sending off. Now the new connection of the same machine takes the place of the old one; the protocol says so too.

**Not tested:** a real relayed link and a real loss of the network; sleep and wake of the PC (only the receiver's part of it); a machine of another Tailscale user (only by the samples).

# From the real Mac to the PC, 2026-12-24

The Mac app on the Mac Studio sent its moving test window (a green bar) to the test copy on the PC (`bun run try:receive`), over the real Tailscale: a direct link, 1 ms. 1280x720. A program held the camera *DeskCam test copy* open and looked at every frame. One run of a minute.

| What | Result |
| --- | --- |
| First contact | The PC asked about the Mac by its Tailscale name. The first picture was on the camera 0.2 s after Allow was pressed. |
| Frames | 30.0 a second for 60 s: 1810 camera frames, never the same picture twice in a row, 29 to 31 new ones in each second. |
| Delay | **Not measured**: it needs the Mac's clock at the same moment. How much it varies was: within about 17 ms to either side, and the same at the end as at the start, so no delay builds up. |
| Menu | *Receiving from macstudios-mac-studio (direct)* |
| Stop sending on the Mac | Black, and the menu says *macstudios-mac-studio stopped sending.* The PC went on waiting. |

One picture of that run, as an app on the PC got it: [mac-to-pc.png](mac-to-pc.png). The bar, its colour and the edges are right. The window's title bar is in it; whether *Hide title bar* was on at the Mac is not known here.

Not tried in this run: 1920x1080, a break in the network, sleep of either machine.

# A busy picture from the Mac to the PC: Try it results, 2026-12-24

Measured with `bun run measure` (see the README) between the Mac Studio and the PC, over the real Tailscale, direct. A window with small scrolling text and a grainy moving picture, all of it changing at once every 5 seconds. A program read the camera *DeskCam test copy* on the PC and the Mac's clock in each picture. The two clocks were compared over ssh before and after, to within 0.3 ms.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Send a busy window | Pass | Numbers below; pictures of both sizes looked at: the small text is sharp, also in motion. |
| 2. Break the connection for ten seconds | Pass | The last picture stayed for 6 s, then black for 4.3 s, and the picture was back within 0.3 s of the network. Nothing was pressed. The break was made by a program on the Mac through which the connection ran, not by the real network. |

| 40 s each | 1280x720 | 1920x1080 |
| --- | --- | --- |
| Frames sent a second | 30.0 | 29.8 |
| New pictures a second on the camera | 29.7 | 29.4 |
| Bit rate | 3.6 to 4.0 Mbit/s | 6.0 to 6.6 Mbit/s |
| **Delay, from the window to the camera** | 51 ms, 95 % under 52, worst 69 | 56 ms, 95 % under 73, worst 140 |
| DeskCam on the Mac, of one core | 5 % | 6 % |
| macOS's video encoder, of one core | under 2 % | under 2 % |
| DeskCam on the PC, of one core | 15 % | 25 % |

- The delay is counted from the moment the window draws, and is 25 to 60 ms from run to run, because the Mac and the camera each count their own 30 pictures a second and fall together differently. For the same reason a picture is now and then shown twice and the next one left out: 27.5 to 29.8 new ones a second in the runs. The camera itself gave 30.0.
- At 1920x1080, three or four pictures are skipped when everything changes at once.

On a bad network, made by the same program on the Mac:

| | Delay, median | New pictures a second |
| --- | --- | --- |
| 3 Mbit/s, 40 ms each way, 1280x720, before the fix | 1661 ms | 6 |
| the same, after it | 96 ms | 17 |
| 8 Mbit/s, 40 ms each way, 1920x1080, after it | 102 ms | 21 |

A part of the 1661 ms was the program's own, which then held up to half a megabyte that a real network would not. With that corrected, the test in `bun run check` gives 1000 ms with the old rule and about 100 with the new one. On these links the picture still stands still for 0.4 to 0.7 s when everything changes at once, and the first second after connecting is poor (up to 1.4 s late), until the Mac knows the link.

Found and fixed, all on the Mac:

- **The gap of 160 to 180 ms after the first frame** was the first video encoder of the program: 0.2 s until it gives a picture, during which the ticks were lost. It now gets ready while the connection is made: at most 35 ms between the first 20 pictures (232 before).
- **On a slow link** the Mac went on encoding for a fast one and only left pictures out. It now measures what the link carries and stays under it.
- **After a break, or when an app opened the camera again,** the first picture was that of before the pause, 5.6 s old in the run. Now it is black until the new one is there.

Nothing was found to change in the Windows app.

Sleep was only pretended: each app got the message that the system sends. The other side was told, showed black or stopped, and the picture was back about 1 s after waking.

Not tested: a real loss of the network, a real relay, lost packets, real sleep, and the camera in a call app. `measure` picks the window and the PC by itself; Apple's picker was not used in these runs, and the menu only in `e2e`.

# About on the Mac: Try it results, 2026-12-24

`bun run check`: 60 Swift tests and 96 others pass. `bun run e2e`: all passed. The dialog was looked at in a test copy of the app with its own identifier; no other DeskCam was running.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Open About while the picture is in use | Pass | `e2e`: 48 pictures arrived at the test receiver in the 1.5 s around it, at most 34 ms apart, and sending went on after it was closed. |
| 2. Click the link | Pass, pressed through accessibility | The default browser opened `https://cv.princerehman.com/DeskCam/`. The page was not published yet, so it said "not found". |
| 3. Choose About twice | Pass | One window, in `e2e` and in the test copy. |
| Light and dark | Pass | Both looked at. Dark was forced on the same panel code in a small program, and switched while the panel was open; the system's own setting was not changed. |

Not tested: a click with the mouse, and whether the dialog comes in front of other apps. The screen of the Mac was locked.

# Promises on the Mac that had no proof: Try it results, 2026-12-24

The Mac's part of N5, N9 and N12 in [unfinished.md](unfinished.md). Mac Studio, macOS 27.2.1, one 1920x1080 monitor, not Retina. `bun run e2e` has a third part for them, of about 25 seconds. The owner's DeskCam was running and kept its process: the test copy has its own name (`io.github.princemanjee.deskcam.e2e`) and settings, and is opened, pressed and quit by itself.

| Promise | Result | How it was shown |
| --- | --- | --- |
| N5: the resolution and Hide title bar are remembered | Pass | 2026-12-24, `e2e`: both changed in the menu of the test copy, Quit, no process left, opened again: the menu has the new choices. Changed back, the same. The picture of a second process with the same settings has 1080 rows with a title bar, then 720 without. |
| N12: opening DeskCam twice opens the picker | Pass | 2026-12-24, `e2e`: the test copy is opened a second time, as a double-click does. Apple's picker comes, in the process that was running, and there is no second one. |
| N12: *Stop Sharing* does the same as Stop | Pass | 2026-12-25, `e2e`, six whole runs in a row: the real button in macOS's own panel is pressed once. DeskCam is stopped, no more frames come, the menu is word for word that after *Stop*, and *Start* brings the same window back. The app ran inside the test program, which opens the panel by calling the picker during a capture. |
| N9: a full-screen window | Pass, after a fix | 2026-12-24 and 25, `e2e`, the same six runs: into full screen, chosen while in it, and back to a window. The content is whole, from its first row to its last, and no frame has a title bar. By hand: with another app in front on another Space, the picture stays. See also the black picture below. |
| N9: a Retina monitor, a second monitor | **Not shown** | 2026-12-24: this Mac has neither. |

Found and fixed: when a window left full screen, its title bar was in the picture for about 0.16 s, because DeskCam still held the measure from full screen, where there is no bar to cut. Now the last picture stays until the bar has been measured again.

Found, and left as it is:

- With the pointer at the top of the monitor, macOS slides the title bar over a full-screen window, also in the picture. DeskCam cuts it off, with the content under it. While it slides in, a strip of it was seen in three frames (0.1 s).
- With a window chosen in Apple's picker, the panel behind macOS's purple menu bar icon did not name DeskCam. It named only RustDesk, which was recording the screen at the same time. So where a user finds *Stop Sharing* for DeskCam is not shown (O14).

Not explained:

- **A black picture in full screen**, in one whole run of `e2e` shortly after midnight, also when the window was chosen again there. A run at 23:10 failed the same three checks, but what its picture was is not recorded; a pointer at the top of the monitor failed one of them too, which the test now allows for. Back as a window it was right. It did not come again in the whole runs after that (seven), nor in about ten of this part alone. While Mission Control was open, all pictures of that part were black too, but it was not seen open in that run. `e2e` now says what was in front and when the Mac was last used, should it come again.
- *Stop Sharing* did nothing in two runs on 2026-12-24, when macOS was asking whether the terminal may go on recording the screen and the test pressed the button at once. It now waits until the panel is open. Which of the two it was is not known.
- macOS does not always open its panel when it is asked, so the test asks up to three times.

# The Mac receives: Try it results, 2026-12-24

Mac Studio, macOS 27.2.1, Tailscale 1.106.3. The sender was a second copy of the real Mac app in the test program, over 127.0.0.1, with made-up answers from Tailscale: **no second computer has sent to the Mac yet.** `bun run check`: 86 Swift and 104 other tests pass, 26 of them about the receiver. The owner's DeskCam kept its process, and the tests have settings of their own. The protocol was not changed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. The preview shows the sender's window at 30 pictures a second | Pass | `e2e`: 30.0 a second were given to the preview over 3 s. Single pictures of the preview, taken off the screen 70 times in that time, had the moving bar at another place 69 times. In earlier runs a lasting capture of the preview saw 90 different places in 3 s, at most 24 ms apart. One picture was looked at. |
| 2. A machine that is not allowed yet | Pass | `e2e`: DeskCam asks. *Refuse*: the sender is told, no picture comes, and it is not asked about again until Receive is next switched on. *Allow*: pictures come, and *Allowed machines* has it. The question was looked at. |
| 3. Close the preview, open it | Pass | `e2e`: closed or minimised, the sender's capture ends and no picture comes. Opened, the bar is on the screen again. |
| 4. Restart | Pass | `e2e` quits with Receive on and a sender connected, and starts again with the same settings: Receive is off, nothing listens, and the machine is still allowed. |
| 5. `bun run check`, `bun run e2e` | Pass | Both on the code with `main` merged in; `e2e`: all 115 checks. The full run before that failed, because macOS gave no pictures to any capture (see below). |

Also shown:

- **Both at once:** while the other Mac's picture was in the preview, this Mac sent its own window to a third receiver. None of the 62 pictures sent was the received one. In the code, received pictures go to the preview only and never into the feed that is sent.
- **Every bad sample** (41) against one receiver: each closed with the reason that the protocol asks for, and the receiver stayed.
- **The real Tailscale:** with Receive off nothing listens; with it on, only this Mac's Tailscale address, port 47653. A connection from this Mac itself was closed without a byte.
- **1920x1080:** 60 pictures in 2 s.
- **Full screen** with the green button: 31 pictures in a second; the screen was looked at. Not a part of `e2e`, because it takes the monitor: `e2e --receive --full-screen`.
- Four rules were taken out of the code one after the other (the user of an approval, no frames before CAMERA, the time limit for HELLO, dropping frames of the old size): a test failed each time.

Found on the way: after many test runs macOS gave pictures to only one capture on the whole Mac, and later to none. A small program without any code of DeskCam showed the same; single screenshots still worked. The cause is not known. Several test runs had crashed while they captured, which may have to do with it. After macOS's capture service (`replayd`) was restarted, with the owner's approval, everything worked again, also two captures at once. `e2e` no longer needs two captures at once.

Not tested: a second computer, Windows as the sender, answering the question with the mouse (the test program pressed the buttons), real sleep, a relayed link, a monitor as the own source while receiving, and what receiving costs in processor time.

# About on Windows: Try it results, 2026-12-24

Done with the test copy. The owner's running DeskCam kept its process throughout, and the camera DLL is byte for byte the installed one, so no new setup is needed.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Open About while the camera is in use | Pass | `e2e`: a program reads the camera while the source keeps changing colour. With the dialog opening, open and closed, every change was in the picture within 0.1 s. |
| 2. Click the link | Pass, with mouse messages sent to the link | One new tab in the default browser, at `https://cv.princerehman.com/DeskCam/`, and the page was there. |
| 3. Choose About twice | Pass | `e2e`: the same single dialog. |
| Light and dark | Pass | Both looked at, also at 200 %. The real dialog code ran in a small program that read its own copy of the setting, switched while the dialog was open; the system's own setting was not changed. |
| Keyboard | Pass | Tab goes to the link and shows it, Esc closes. |

Not tested: a contrast theme, a larger text size in Windows, moving the dialog between monitors of different scale, and a screen reader.

# Promises on the Mac, on 027f3a3: Try it results, 2026-12-25

Mac Studio, macOS 27.2.1, one 1920x1080 monitor, not Retina. Head `027f3a3`, with `main` merged in. `bun run check`: 87 Swift and 104 other tests pass. `bun run e2e` was run twice. The test copy did all the pressing, and no test app or window is left open. The owner's running DeskCam was not touched.

| Promise | Result | How it was shown |
| --- | --- | --- |
| N5: the resolution and Hide title bar are remembered | Pass | 2026-12-25, `e2e`, both runs: both changed in the test copy's menu, then Quit, no process left, opened again: the menu has the new choices. Changed back, the same. The picture of the restarted copy has 1080 rows with a title bar, then 720 without. |
| N9: a full-screen window | Pass | 2026-12-25, `e2e`, both runs: the window fills the monitor, its whole content from the first row to the last, and no title bar in any frame, also when chosen in full screen. Back as a window: its content only. |
| N9: a Retina monitor, a second monitor | Not shown | This Mac has neither. |
| N12: opening DeskCam twice opens the picker | **Not shown** | 2026-12-25, `e2e`, both runs, and the `--system` part alone: the second open presents no picker. The same happens on the pre-merge head `da921bf`, so the merge did not cause it. The cause is not known. |
| N12: *Stop Sharing* does the same as Stop | **Not shown** | 2026-12-25, both runs, and alone: macOS's panel did not appear for the app after three presents, so the button could not be pressed. The same on `da921bf`. |

Found on the way:

- **The picker stopped presenting** on this Mac between the acceptance of 06:20 on 2026-12-25 and this run. Nothing in the code path changed. The earlier fix for this symptom was restarting macOS's capture service (`replayd`), with the owner's approval; that is filed as a decision for the owner, and nothing was restarted.
- **One receive check flaked once:** in the first run, 1 of 62 pictures on the third machine was not this Mac's own window (the check counts any picture without blue). The second run had none. The picture was not kept, and the cause is not known.
- A DeskCam process started on 24 December at 22:11 runs from `build/DeskCam.app` in this worktree. It is the owner's, and it was left alone.
