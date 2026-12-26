# Quick Start

**Quick Start** | [Install](install.md) | [User Guide](user-guide.md) | [Developer Guide](developer-guide.md)

![Artwork: a play symbol of frosted glass in front of an orange disc.](../../site/img/guide-quick-start.webp)

DeskCam turns one window, one monitor or one camera you already have into a webcam. You pick it, and your call app sees a camera named **DeskCam**.

**It is a camera on Windows 11 and on Linux.** I have never run it on a real Linux computer: go to [On Linux](#on-linux). The Mac app is not a camera: call apps on the Mac do not list it. It shows the picture in a preview: go to [On a Mac](#on-a-mac).

Your computers can all [send their picture to each other](user-guide.md#between-your-computers).

This is a beta. On Windows, the camera has been seen working in one call app, in a browser and in the Camera app that comes with Windows. On Linux, it worked in test calls in two browsers and one call app, in a virtual machine.

## On Windows 11

1. Download the [Windows zip](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-windows-x64.zip). Right-click it, choose **Extract All...**, and extract it to a folder you will keep. `DeskCam.exe` and `deskcam_source.dll` belong together.
2. Start `DeskCam.exe`. If Windows shows *Windows protected your PC*, the [Install guide](install.md#the-warning-windows-shows) explains why and what your options are.
3. The first time only, DeskCam offers a one-time setup that adds its camera to Windows. Press **OK**, then **Yes** when Windows asks for administrator rights.
4. The window *DeskCam - choose a source* opens. Click a monitor, a window or a camera in the list. Its picture appears on the right, as a call will get it.
5. Press **Use this source**. The window closes, and DeskCam stays in the notification area beside the clock. If you do not see its icon, click the **^** arrow there.
6. In your call app, open the video settings and choose the camera **DeskCam**. Most apps list it as *DeskCam (Windows Virtual Camera)*.

That is it: the people in your call see what you picked.

![The way of the picture: your window, the one you pick. Then DeskCam, which fits it to the frame. Then the camera named DeskCam. Then your call app, which shows it to the others.](../../site/img/diagrams/one-pc.svg)

**DeskCam is not in the list?** Reopen the camera menu of the call app, or restart the app. Some apps read the list of cameras only once.

**No call to test with?** Open the Camera app that comes with Windows. If it shows another camera, switch to DeskCam there.

### Change it or stop it

Click the DeskCam icon beside the clock to open its menu:

- **Choose source...** switches to another window, monitor or camera, also in the middle of a call.
- **Stop camera** takes the camera away. **Start camera** brings it back with the same source.
- **Quit** ends DeskCam, and the camera goes with it.

## On a Mac

You need macOS 15.2 or later and a Mac with an M chip.

1. Download the [Mac zip](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-mac-arm64.zip), open it, and drag **DeskCam** to your Applications folder.
2. Open DeskCam. The first time, macOS stops it, because the app is not notarised. The [Install guide](install.md#what-macos-says) shows how to allow it.
3. A camera icon appears in the menu bar. There is no icon in the Dock.
4. Click the icon and choose **Choose window or monitor...**. Press **Share This Window** on a window, or **Share Entire Screen**. To show a camera of your Mac, open **Choose camera** and click it. The first time, macOS asks whether DeskCam may use the camera.
5. The window *DeskCam Preview* shows the picture.

To use that picture in a call, send it to a Windows PC or a Linux computer of yours, where DeskCam is a camera: [Between your computers](user-guide.md#between-your-computers). A Mac can also show the picture that another computer of yours sends.

## On Linux

You need Ubuntu 26.04 on an x86-64 processor, with GNOME, KDE Plasma or Xfce. On GNOME and Plasma it was tested on an ARM processor only.

1. Download [the package](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-linux-x64.deb). In the folder with it, run `sudo apt install ./DeskCam-0.9.0-beta.2-linux-x64.deb`. The [Install guide](install.md#linux) says what that does.
2. Start **DeskCam** from your list of apps. Its window opens, with a preview, and its icon appears in the tray.
3. Press **Choose window or monitor...** and pick one. On GNOME and Plasma, the desktop shows its own dialog. On GNOME, press **Share** there; Plasma takes the one you click. On Xfce, DeskCam shows a list: press **Use this source**. To show a camera, open **Menu > Choose camera**.
4. In your call app, choose the camera **DeskCam**.

You can close the window: DeskCam stays in the tray. **Quit** in its menu ends it.

## Where to go from here

- [Install](install.md): the warnings, updating and removing DeskCam
- [User Guide](user-guide.md): every menu item, the limits, and what to do when something is wrong
- [Developer Guide](developer-guide.md): build it yourself, or fork it

Something not working? [Open an issue](https://github.com/princemanjee/DeskCam/issues) and tell me what you did and what you saw.
