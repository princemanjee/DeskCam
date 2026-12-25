# User Guide

[Quick Start](quick-start.md) | [Install](install.md) | **User Guide** | [Developer Guide](developer-guide.md)

![Artwork: an open book of frosted glass with a yellow disc above it.](../../site/img/guide-user-guide.webp)

What DeskCam does, how to use it, and where it stops. If you have not started it yet, begin with the [Quick Start](quick-start.md).

- [What DeskCam is](#what-deskcam-is)
- [On Windows](#on-windows)
- [On the Mac](#on-the-mac)
- [On Linux](#on-linux)
- [Between your computers](#between-your-computers)
- [When something is wrong](#when-something-is-wrong)
- [What has not been tried yet](#what-has-not-been-tried-yet)

## What DeskCam is

DeskCam shows **one window, one monitor or one camera** of your computer as a webcam, so that a call app which only takes a camera can show your window.

It has no sound, effects, overlays, scenes, recording or streaming, and it shows one source at a time. Choose your microphone in the call app, as you always do.

| | Windows 11 | Mac | Linux |
| --- | --- | --- | --- |
| Pick a window or monitor | Yes | Yes | Yes |
| Pick a camera of this computer | Yes | Yes | Yes |
| Camera for call apps | Yes | **No** | Yes |
| Hide title bar | Yes | Yes | On X11 only |
| 1280 x 720 or 1920 x 1080, 30 pictures a second | Yes | Yes | Yes |
| Send to another computer of yours | Yes | Yes | Yes |
| Receive from another computer of yours | Yes, as the camera | Yes, in the preview | Yes, as the camera |
| Download | Yes | Yes | **Not yet** |

**The Linux app has no download yet, and it has never run on a real Linux computer.** It was tried in virtual machines and containers: see [what has not been tried yet](#what-has-not-been-tried-yet).

## On Windows

DeskCam lives in the notification area beside the clock. Click its icon to open the menu. If the icon is not there, click the **^** arrow.

### Pick a source

The window *DeskCam - choose a source* opens when DeskCam starts, and whenever you choose **Choose source...**.

- Monitors are listed first, then the open windows, then the cameras of this PC. DeskCam's own camera is left out.
- The picture on the right is what the camera will show.
- Press **Use this source**, double-click the line, or press Enter.

You can switch during a call. The call keeps its camera and shows the new source.

### Use a camera of this PC

Choose a line that begins with **Camera:**. The first picture can take a few seconds.

- **The camera is on only while its picture is needed:** while it is selected in the window for choosing a source, while an app uses DeskCam, or while a computer that you send to uses the picture. It goes off within 3 seconds after that.
- The camera is shown whole, with black bars if it has another shape. It is not mirrored, so text that you hold up can be read. **Hide title bar** does nothing to it.
- If you unplug it, the picture turns black and DeskCam tells you. Choose a source again, also after you plug it back in.
- If it gives no picture, the menu says why, and DeskCam tries again every 2 seconds. Most cameras can be used by one app at a time, so choose **DeskCam** in the call app, not the camera itself.

### The menu

![A drawing of the menu on Windows. Its lines are in the table below. Resolution opens a choice of 1280 x 720 and 1920 x 1080. Send to opens a list of your other computers. Allowed machines opens a list to remove a machine from.](../../site/img/diagrams/menu-pc.svg)

This is a drawing. The grey line at the top names your own window, monitor or camera.

| Item | What it does |
| --- | --- |
| The grey line at the top | What is chosen now, or why its camera gives no picture |
| **Choose source...** | Picks another window, monitor or camera |
| **Stop camera** / **Start camera** | Takes the camera away from Windows, or brings it back with the same source |
| **Resolution** | 1280 x 720 (the default) or 1920 x 1080 |
| **Hide title bar** | Leaves the title bar out of the picture: [see below](#hide-title-bar) |
| **Send to** | Sends the picture to another computer of yours: [see below](#between-your-computers). While it is on, **Stop sending** is here instead, and the icon is orange with an arrow. |
| **Receive from my machines** | Shows the picture that another computer of yours sends: [see below](#between-your-computers) |
| **Allowed machines** | The machines you allowed to send. Choose one to remove it. The item is there once you have allowed one. |
| **About DeskCam** | Says what DeskCam is and which version you have, with a link to its page |
| **Quit** | Ends DeskCam. The camera is gone. |

**Change the resolution before a call, not during it.** The camera is taken away and added again, so a running call has to select DeskCam once more.

### What the picture shows

- You see the whole content of the window, in its own proportions. Where it does not fill the picture, there are black bars.
- The picture follows the window when you move or resize it.
- **A minimised window** is not drawn by Windows, so the last picture stays. If it was minimised already when you chose it, or when the call app opened the camera, the picture is black. Restore the window.
- **A closed window** turns the picture black, and the camera stays. Choose another source.
- **A monitor** is always shown whole, with everything that appears on it. Pick a window when you want to show only that window.

![A real picture from DeskCam: a narrow test window, whole, with black bars on both sides.](../../site/img/narrow-window.webp)

This is a real picture from DeskCam, of a narrow test window.

### Hide title bar

This is on when you first start DeskCam, and DeskCam remembers your choice. It leaves the title bar and the frame out of the picture. The window on your desktop does not change.

- **Ordinary windows** are cut to their content exactly. A menu bar goes with the title bar.
- **Windows that draw their own title bar,** as browsers and many modern apps do, are asked which part of them is the title bar. Tabs in the title bar go with it.

Its limits:

- Some windows do not say how high their title bar is. DeskCam then cuts a standard height, and the lower part of a taller bar stays. A program that runs as administrator is one example.
- A window without a visible title bar, which does not say so either, loses that same height from the top of its content.
- Some apps name a little more than you see, so a maximised window can lose a few pixels at the top.
- For less than half a second after you maximise, restore or move a window to a monitor with another scale, a few lines of content may be missing.

If something you need is cut off, turn **Hide title bar** off. The whole window is back at once.

### When it captures

DeskCam captures your window or monitor, or has your camera on, only while an app is using the camera DeskCam, while the window for choosing a source is open, or while a computer that you send to is using the picture.

## On the Mac

**This is not a camera.** Call apps on the Mac do not list DeskCam. You use it to see the picture in a preview, to [send it to your other computers](#between-your-computers), and to [see what they send](#receive-on-the-mac).

DeskCam is a camera icon in the menu bar. It has no icon in the Dock.

### Pick a source on the Mac

Choose **Choose window or monitor...**. The picker of macOS opens. Press **Share This Window** on a window, or **Share Entire Screen**. The preview opens.

![The real preview window of DeskCam on a Mac, showing a test window.](../../site/img/mac-preview.webp)

If you cancel, DeskCam goes on with the source it had.

### Choose a camera on the Mac

Open **Choose camera** and click a camera. The preview opens and shows it.

The first time, macOS asks whether DeskCam may use the camera. Windows and monitors never need this. If you refuse, DeskCam keeps the source it had, and its menu says how to allow the camera: **System Settings > Privacy & Security > Camera**. Then choose the camera again. After an update of DeskCam, macOS may ask once more.

- **The camera is on only while someone can see it:** while the preview is open and not minimised, or while the other computer uses the picture. Otherwise the picture is black and the camera is off.
- The picture is not mirrored, so text that you hold up can be read.
- A camera whose picture has another shape is shown whole, with black bars.
- If you unplug the camera, or it gives no picture for 5 seconds, the picture turns black and the menu says so. Choose another source. If the camera is still there, **Stop** and then **Start** tries it again.

### The Mac menu

![A drawing of the menu on the Mac. Its lines are in the table below. Choose camera opens a list of the cameras of this Mac. Send to opens a list of your other computers, with the offline ones in grey. Allowed machines opens a list to remove a machine from.](../../site/img/diagrams/menu-mac.svg)

This is a drawing. The grey line at the top says what DeskCam shows on your Mac.

| Item | What it does |
| --- | --- |
| The grey line at the top | What DeskCam shows now |
| **Choose window or monitor...** | Picks another source |
| **Choose camera** | Shows a camera of this Mac: [see above](#choose-a-camera-on-the-mac) |
| **Show preview** | Opens the preview again after you closed it |
| **Stop** / **Start** | Ends the recording, or starts it again with the same source |
| **Send to** | Sends the picture to another computer of yours. While it is on, **Stop sending** is here instead. |
| **Receive from my machines** | Shows the picture that another computer of yours sends: [see below](#receive-on-the-mac) |
| **Allowed machines** | The machines you allowed to send. Choose one to remove it. The item is there once you have allowed one. |
| **Hide title bar** | Leaves the title bar out of the picture |
| **1280 x 720**, **1920 x 1080** | The size of the picture. While you send, the other computer decides. While you receive, it is the size you ask for. |
| **About DeskCam** | Opens a small window that says what DeskCam is and which version you have, with a link to its page |
| **Quit DeskCam** | Ends DeskCam |

### Good to know on the Mac

- **Closing the preview does not stop the recording.** While you are not sending, DeskCam goes on recording the window or monitor until you choose **Stop**. A camera goes off. macOS shows its purple sharing button while it records.
- **Hide title bar** leaves out the whole bar of ordinary Mac windows, with the toolbar in it. Apps that place their own window buttons lose only the standard height, and the lower part of their bar stays. A window that has a title bar without the three round buttons, as some dialogs do, keeps its bar.
- **A minimised window keeps its last picture.** So does a window that its app only hides when you close it. When the window is really gone, the picture turns black and the menu says so.
- Sheets and pop-ups that belong to the window are not in the picture.

### Receive on the Mac

Both computers must be in the same private network, signed in as the same user. **Send to** names the program for it when it is not running.

1. Turn on **Receive from my machines**. The preview opens and says that it waits.
2. On the other computer, choose this Mac under **Send to**.
3. The first time only, DeskCam asks whether that computer may send its picture. Press **Allow**.

The preview shows the picture. Make it as large as you like, or press its green button for full screen.

- **The other computer records only while you can see the preview.** Close or minimise it, and the recording there stops. Open it again, and the picture is back.
- While Receive is on, the preview does not show your own source. You can still send that source to another computer. The picture you receive is never sent on.
- When the picture ends, the preview is black and says why.
- Receive is off every time DeskCam starts. [Who can send to you](#who-can-send-to-you) is the same as on the PC.

## On Linux

DeskCam for Linux is a camera for call apps, as on Windows. It is for Ubuntu 26.04 with GNOME, KDE Plasma or Xfce. There is no download yet: [how to build and install it](install.md#linux).

Start **DeskCam** from your list of apps. A window opens with a line that says what is shown, a preview, and two buttons: **Choose window or monitor...** and **Menu**. The DeskCam icon in the tray has the same menu.

- **Closing the window leaves DeskCam in the tray.** Start it again, or choose **Show preview**, and the window is back. On a desktop without a tray, closing the window ends DeskCam.
- **The camera DeskCam is there from the start,** and black until you pick something.

### Pick a source on Linux

Choose **Choose window or monitor...**. What opens depends on the desktop:

| Desktop | What opens |
| --- | --- |
| GNOME and KDE Plasma (Wayland) | The desktop's own dialog. On GNOME, pick a window or a monitor and press **Share**. On Plasma, click it. DeskCam does not learn which one it is, so the menu says *Showing a window* or *Showing a monitor*. |
| Xfce (X11) | DeskCam's own list with a preview, monitors first. Press **Use this source**. |

If you cancel, DeskCam goes on with the source it had. It does not remember the source after a restart.

### Choose a camera on Linux

Open **Choose camera** and click a camera. DeskCam's window opens and shows it.

- **The camera is on only while its picture is needed:** while DeskCam's window is open and not minimised, while an app uses DeskCam, or while a computer that you send to uses the picture. It goes off about 2 seconds after that.
- The picture is not mirrored, and one with another shape is shown whole, with black bars.
- If you unplug it, or it gives no picture for 5 seconds, the picture turns black and the menu says so. Plugging it in again does not bring it back: choose it again.

### The Linux menu

![A drawing of the menu on Linux. Its lines are in the table below. Choose camera opens a list of the cameras of this computer. Resolution opens a choice of 1280 x 720 and 1920 x 1080. Send to opens a list of your other computers, with the offline ones in grey. Allowed machines opens a list to remove a machine from.](../../site/img/diagrams/menu-linux.svg)

This is a drawing of the menu on X11.

| Item | What it does |
| --- | --- |
| The grey lines at the top | What is shown now, or why the picture is black |
| **Choose window or monitor...** | Picks another window or monitor |
| **Choose camera** | Shows a camera of this computer: [see above](#choose-a-camera-on-linux) |
| **Show preview** | Opens the window of DeskCam |
| **Stop camera** / **Start camera** | Takes the camera away from call apps, or brings it back with the same source |
| **Resolution** | 1280 x 720 (the default) or 1920 x 1080. While an app uses the camera, the change waits until it stops. |
| **Hide title bar** | On X11: leaves the title bar out of the picture. On Wayland it is grey. |
| **Send to** | Sends the picture to another computer of yours: [see below](#between-your-computers). While it is on, **Stop sending** is here instead, and the icon has an arrow. |
| **Receive from my machines** | Shows the picture that another computer of yours sends, in the camera: [see below](#between-your-computers) |
| **Allowed machines** | The machines you allowed to send. Choose one to remove it. The item is there once you have allowed one. |
| **About DeskCam** | Says what DeskCam is and which version you have, with a link to its page |
| **Quit** | Ends DeskCam. The camera is gone. |

### Good to know on Linux

- **On Wayland the title bar stays in the picture.** The desktop does not tell DeskCam where it ends. So GNOME and Plasma always show it.
- **On X11, an app that draws its own title bar keeps it,** also with **Hide title bar** on. Ordinary windows are cut to their content exactly.
- **A minimised window keeps its last picture.** A closed one turns black, and DeskCam asks for another source.
- **One app at a time can use the camera.** The second one is refused.
- An app that takes its cameras from PipeWire, and not from the system directly, may not list DeskCam.

## Between your computers

Every computer that runs DeskCam can send its picture to your others and show theirs, whether it runs Windows, macOS or Linux. The steps are the same each way. Only the place where you see the picture differs:

| The computer that receives | Where the picture is |
| --- | --- |
| A Windows PC | In the camera **DeskCam**, so in your call app |
| A Linux computer | In the camera **DeskCam**, and in DeskCam's window |
| A Mac | In [the preview](#receive-on-the-mac). Call apps on the Mac do not list it. |

![The way of the picture. On the computer that sends: your window, then DeskCam, which sends the picture. It goes over a private network, encrypted. On the computer that receives, here one with Windows or Linux: DeskCam receives it, the camera named DeskCam gets it, and your call app shows it.](../../site/img/diagrams/mac-to-pc.svg)

You need:

- DeskCam on both, [installed](install.md) and started
- The same private network on both, signed in as the same user. **Send to** names the program for it when it is not running. It connects your own computers and encrypts what goes between them.

### Do it

1. **On the computer that receives,** turn on **Receive from my machines** in the DeskCam menu. The picture is black, and the menu says *Waiting for one of your machines*.
2. **On the computer that sends,** pick a window, a monitor or a camera.
3. **On the computer that sends,** open **Send to** in the DeskCam menu and choose the other one. A computer that is offline is grey.
4. **On the computer that receives,** the first time only, DeskCam asks whether the other one may send its picture. Press **Allow**.
5. **If a PC or a Linux computer receives,** choose the camera **DeskCam** in the call app, as always. On a Mac, look at the preview.

To end it, choose **Stop sending** on the one, or turn off **Receive from my machines** on the other. A PC or a Linux computer then goes back to the source you had chosen on it, if there was one.

You can choose another source while you send. The connection stays.

### Both at once

One computer can send and receive at the same time. It always sends its own source, never the picture that it receives, so no picture goes round in a loop.

The camera shows one thing at a time: on a PC or a Linux computer, choosing a source turns Receive off, unless that computer is sending.

### Who can send to you

- **Both switches are off every time DeskCam starts.** While Receive is off, nothing listens.
- DeskCam asks the private network who is connecting. It is built to close a machine that is not yours without an answer, before you are asked anything.
- A new machine of yours needs your **Allow** once. If you refuse it, you are not asked again until you next turn Receive on.
- To take a machine off the list, open **Allowed machines** and choose it.

DeskCam trusts the machine, not the person at it. Do not allow a computer that other people use, or one that passes on other people's network traffic.

### What to expect

- **The computer that receives sets the size** of the picture. The other one records for it only while the picture is used: while an app uses the camera DeskCam, or while the preview on a Mac or the window on Linux is open.
- **The delay is short on a direct connection.** I sent a busy window at 1280 x 720 for a minute each way:

  | From | To | New pictures a second | Delay, in the middle |
  | --- | --- | --- | --- |
  | PC | Mac, on the home network | 28 | 43 ms |
  | Mac | PC, on the home network | 27 | 60 ms |
  | PC | another PC, over the internet | 28 | 68 ms |
  | That other PC | the first one, over the internet | 29 | 72 ms |

  Your network will differ.

  Linux ran in a container on the Mac, not on a computer of its own, and in no private network. A minute each way at 1280 x 720 gave 29 to 30 new pictures a second and 30 to 59 ms with that Mac, and 27 to 29 a second and 65 to 68 ms with a Windows laptop over the internet. At 1920 x 1080, sending to that laptop fell up to 2 seconds behind once. The cause was the way in which the test passed the picture on.
- **Between a Mac and Linux, build both from the same source.** The Mac app of 0.9.0-beta.1 gives a smeared picture on Linux.
- **Direct or relayed:** the menu says which one you have. Relayed is slower.
- **On a slow connection** the picture gets coarser and less smooth, but not much later. When everything in the window changes at once, a Mac or a Linux computer sends the new picture coarse at first, and it gets sharp in a second or two. From a Windows PC it may stand still for a moment instead, and when the network gets slow it can be more than a second late. The Mac app of 0.9.0-beta.1 can be late like that too: the correction came after it.
- **When the connection is lost,** the last picture stays for about 6 seconds, then it is black. The computer that sends tries again until you stop it, and the picture comes back by itself.
- **If DeskCam stops sending by itself,** the menu says why: *Not sending: ...*

## When something is wrong

### On the PC

| What you see | What to do |
| --- | --- |
| The call app does not list DeskCam | Open the DeskCam menu. If it says **Start camera**, the camera is off: choose it. Then reopen the camera menu of the call app, or restart the app. |
| *Windows could not start the DeskCam camera* | Open **Settings > Privacy & security > Camera**. Camera access and **Let desktop apps access your camera** must be on. |
| The picture is black | Restore the window if it is minimised. If it was closed, choose another source. Windows also lets an app block capture of its windows, as some do for protected video. |
| *... gives no picture. Another app may be using it.* | Close the other app that uses this camera, or choose **DeskCam** in it. The picture comes back by itself. |
| *Windows does not let DeskCam use the camera* | Open **Settings > Privacy & security > Camera** and turn on **Let desktop apps access your camera**. |
| The call lost its camera after a change of resolution | Select DeskCam in the call app again. |
| The call app cannot open the camera | Another app may be using it. Close that one and try again. |
| DeskCam asks for the setup again | Its camera file has changed, normally after an update. Allow it. |
| A strip of title bar stays, or content is missing at the top | Read the limits of [Hide title bar](#hide-title-bar), or turn it off. |

### On Linux itself

| What you see | What to do |
| --- | --- |
| *The DeskCam camera is not installed* | Run the command that DeskCam names, and restart the computer. |
| *Another program uses the camera module of this computer* | Another program has set up the module for a camera of its own. DeskCam changes nothing there. Remove that setup, or go without DeskCam's camera: the preview, sending and receiving still work. |
| The call app does not list DeskCam | Open the DeskCam menu. If it says **Start camera**, choose it. Then reopen the camera menu of the call app, or restart the app. |
| The call app cannot open the camera | Another app may be using it. Close that one and try again. |
| *The camera changes to ... when the app stops using it* | Nothing is wrong. Stop the camera in the call app for a moment, and the new size is there. |
| *The camera gives no picture* | Close the other app that uses this camera, and choose the camera again. |
| Nothing happens after **Share** | Wait. In two test runs on GNOME the desktop's own dialog got stuck, and the picture came more than a minute late. DeskCam cannot prevent it. |

### Between two computers

| What you see | What to do |
| --- | --- |
| **Send to** says that a program *is not running* | That program is your private network. Install or start it on this computer, and sign in. |
| **Send to** says *No other computer of yours* | Sign in to the private network on the other computer as the same user. |
| The menu says *Cannot receive now* | Read the line below it. The private network may not be running here, or another program uses the port, such as a second DeskCam. |
| The menu says that the other computer refused, is off or does not have Receive on | Turn on **Receive from my machines** on the other computer and choose it under **Send to** again. If it is a PC and Receive is on already, Windows Firewall may be blocking DeskCam there: check whether you once declined when it asked. |
| *Waiting until ... allows this Mac*, *this PC* or *this computer* | Press **Allow** on the other computer. The question waits for two minutes. |
| *Connected to ..., its camera is not in use* | Nothing is wrong. Open the camera in an app there, or the preview on a Mac. |

Still stuck? [Open an issue](https://github.com/princemanjee/DeskCam/issues). Tell me your version of Windows, macOS or Linux, what you did, and what the DeskCam menu says.

## What has not been tried yet

I would rather tell you here than have you find out in a call:

- **Call apps on Windows:** the camera has been seen working in one call app, in a browser and in the Camera app that comes with Windows. Other call apps have not been checked one by one.
- **Windows:** a real monitor with a display scale other than 100 %, and two apps that open the camera at once.
- **Mac:** a Retina monitor, more than one monitor, and any macOS other than 27.2.1.
- **Linux:** GNOME and Plasma on x86-64: both were tested on ARM only. A real Linux computer, its Secure Boot, an update of its kernel, real sleep, and what DeskCam costs in processor time. Also a call made by a person: the test calls in two browsers and a call app were made by a program, on an ARM processor. The package for x86-64 was a camera on a computer made of software and was used on an Xfce desktop, but never both at once.
- **Linux in a real private network.** The network's answers were made up. Linux to Linux ran between two copies on one computer.
- **A camera as the source, on Windows, the Mac and Linux:** a real camera, and what each system says when it does not allow it. So far only cameras made by the tests.
- **Between machines:** Mac to Mac between two Macs, as I have only one: there it ran between two copies of DeskCam. Also a real relayed connection, a computer that really goes to sleep, and a machine of another user of the private network. The last one is tested only with made-up answers.

What was tested, and how, is in [verification.md](../verification.md). Every open point is in [unfinished.md](../unfinished.md).
