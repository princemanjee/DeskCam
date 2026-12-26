# Install

[Quick Start](quick-start.md) | **Install** | [User Guide](user-guide.md) | [Developer Guide](developer-guide.md)

![Artwork: an open box of frosted glass with a teal disc above it.](../../site/img/guide-install.webp)

How to install, update and remove DeskCam, and what the security warnings mean.

| | Windows 11 | Mac | Linux |
| --- | --- | --- | --- |
| What you get | A camera named **DeskCam** for your call apps | The picture in a preview. **It is not a camera.** | A camera named **DeskCam** for your call apps |
| How you get it | [Download the zip](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-windows-x64.zip) | [Download the zip](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-mac-arm64.zip) | [Download the package](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-linux-x64.deb) |
| Can show | A window, a monitor or a camera of this PC | A window, a monitor or a camera of this Mac | A window, a monitor or a camera of this computer |
| Needs | Windows 11 on an x64 processor | macOS 15.2 or later, on a Mac with an M chip | Ubuntu 26.04 on an x86-64 processor, with GNOME, KDE Plasma or Xfce |
| Sends to and receives from your other computers | Yes | Yes | Yes |
| Administrator | Once, to add the camera | No | Once, to install the package |
| Permissions | Camera access for desktop apps must be on | None for a window or a monitor: your pick is the permission. For a camera, macOS asks once. | None |

To [send the picture from one computer to another](user-guide.md#between-your-computers), both must also be in the same private network, signed in as the same user. The menu **Send to** names the program for it when it is not running. For the camera alone you do not need it.

The Mac app has been tried on macOS 27.2.1 only. The Linux app has been tried in virtual machines and containers only, never on a real Linux computer.

- [Before you start](#before-you-start)
- [Windows 11](#windows-11)
- [Mac](#mac)
- [Linux](#linux)

## Before you start

DeskCam has no signing certificate for Windows and is not notarised for macOS. Windows and macOS therefore warn you, and they are right to: they cannot tell you who made the file. The package for Linux is not signed either, and `apt` does not tell you so.

You have two ways to be sure of what you run:

- **Check the download.** Compare the file's SHA-256 with the one on the releases page: it is in the small file with the same name and `.sha256` at the end. Capital and small letters count as the same. Put the name of your file in place of `DeskCam.zip`.

  Windows, in PowerShell:

  ```powershell
  Get-FileHash .\DeskCam.zip
  ```

  Mac, in Terminal:

  ```sh
  shasum -a 256 DeskCam.zip
  ```

  Linux, in a terminal:

  ```sh
  sha256sum DeskCam-*.deb
  ```

- **Build it yourself** from the source: see the [Developer Guide](developer-guide.md#build).

## Windows 11

### Install

1. Download the [Windows zip](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-windows-x64.zip). Its checksum and other versions are on the [releases page](https://github.com/princemanjee/DeskCam/releases).
2. Right-click it and choose **Extract All...**. Extract it to a folder you will keep. Do not start DeskCam from inside the zip.
3. Keep `DeskCam.exe` and `deskcam_source.dll` together in that folder. DeskCam needs both.
4. Start `DeskCam.exe`.

There is no installer and no entry under *Installed apps*. DeskCam does not start with Windows; start it when you need it.

### The warning Windows shows

Windows can show **Windows protected your PC** for an unsigned program that it does not know yet. If you trust the file:

1. Click **More info**.
2. Click **Run anyway**.

On a computer that an organisation manages, **Run anyway** may be missing. Then its administrator decides.

**Smart App Control** is stricter. When it is on, it can block an unsigned program, and [there is no exception for a single app](https://support.microsoft.com/en-us/windows/smart-app-control-frequently-asked-questions-285ea03d-fa88-4d56-882e-6698afdb7003). You find it in **Windows Security**, under **App & browser control**. If it blocks DeskCam, DeskCam cannot run while it is on. Turning it off lowers the protection of the whole computer, so weigh that before you do it for one tool.

### The one administrator step

The first time, DeskCam says that it *needs a one-time setup to add its camera to Windows*.

1. Press **OK**.
2. Windows asks whether you want to allow this app to make changes to your device. Press **Yes**. If you are not an administrator, somebody who is has to enter their password.

Why it is needed: Windows loads a camera inside its own camera service, not inside DeskCam. That service has to find DeskCam's camera file, so the file is registered once for the whole computer.

What it does:

- copies `deskcam_source.dll` to `C:\Program Files\DeskCam`
- registers that file in the registry, under `HKEY_LOCAL_MACHINE\SOFTWARE\Classes\CLSID`

From then on DeskCam runs without administrator rights. If you press **Cancel** instead of **OK**, DeskCam closes and nothing has changed.

### Update

1. Choose **Quit** in the DeskCam menu.
2. Replace both files with those from the new zip.
3. Start `DeskCam.exe`. It asks for the setup again only when the camera file has changed.

Your settings stay.

### Uninstall

1. Choose **Quit** in the DeskCam menu.
2. Open the folder with `DeskCam.exe`, right-click an empty spot and choose **Open in Terminal**. Then run:

   ```powershell
   .\DeskCam.exe --uninstall
   ```

   Press **Yes** when Windows asks for administrator rights. DeskCam shows no message when it is done.
3. Check that `C:\Program Files\DeskCam` is gone. If the camera service was still using the file, Windows removes it at the next restart.
4. Delete the folder with `DeskCam.exe`.

The command is written to undo the whole setup, but there is no recorded test of it yet. That is why step 3 asks you to check.

Your settings and the list of allowed machines stay in the registry. To remove those too, run this in the same window:

```powershell
Remove-Item HKCU:\Software\DeskCam -Recurse
```

If it says that the path does not exist, there were no settings to remove.

## Mac

**DeskCam on the Mac is not a camera.** Call apps on the Mac will not list it. It shows a window, a monitor or a camera in a preview, sends that picture to your other computers, and shows the picture that they send.

### Install

1. Download the [Mac zip](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-mac-arm64.zip) and open it. Its checksum and other versions are on the [releases page](https://github.com/princemanjee/DeskCam/releases).
2. Drag **DeskCam** to your Applications folder.
3. Open it, and allow it as described below.

### What macOS says

macOS checks whether an app that you downloaded was notarised, which means checked by the maker of macOS. DeskCam is not notarised, so the first time macOS does not open it, and says that it cannot verify the app. If you trust the file:

1. Open DeskCam once and close the warning. Do not move the app to the Trash.
2. Open **System Settings > Privacy & Security** and scroll down to **Security**.
3. Click **Open Anyway** for DeskCam. The button is there for about an hour after you tried to open the app.
4. Confirm, and enter your login password.

macOS remembers this, and DeskCam opens normally from then on. Expect to do it again for a new version. The Mac User Guide describes the same steps under *Open a Mac app from an unknown developer*.

After that, macOS asks for no permission to show a window or monitor. You pick it in macOS's own picker, and that pick is the permission. The first time you choose a camera, macOS asks whether DeskCam may use it, and it may ask once more after an update. While DeskCam records a window or monitor, macOS shows its purple sharing button in the menu bar and on the window.

### Update

1. Choose **Quit DeskCam** in its menu.
2. Replace DeskCam in Applications with the new one, and allow it again if macOS asks.

### Uninstall

1. Choose **Quit DeskCam** in its menu.
2. Drag DeskCam from Applications to the Trash.
3. To remove its settings too, run this in Terminal:

   ```sh
   defaults delete io.github.princemanjee.deskcam
   ```

   If it says that the domain was not found, there were no settings to remove.

## Linux

**DeskCam has never run on a real Linux computer,** only in virtual machines and containers. On GNOME and Plasma it was tested on an ARM processor only, not on x86-64. If you try it, [tell me how it went](https://github.com/princemanjee/DeskCam/issues).

It is made for Ubuntu 26.04. Ubuntu 24.04 is too old: its camera module cannot do what DeskCam needs.

### Install

Download [the package](https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-linux-x64.deb). Then, in the folder with the package:

```sh
sudo apt install ./DeskCam-0.9.0-beta.2-linux-x64.deb
```

Both in a terminal:

```sh
wget https://github.com/princemanjee/DeskCam/releases/download/v0.9.0-beta.2/DeskCam-0.9.0-beta.2-linux-x64.deb
sudo apt install ./DeskCam-0.9.0-beta.2-linux-x64.deb
```

What it does:

- installs DeskCam and the libraries it needs, all from Ubuntu
- installs the camera module `v4l2loopback` for your kernel. Ubuntu signs it, so Secure Boot can stay on.
- sets up one camera named **DeskCam**, now and at every start of the computer

You do not have to restart, unless the last lines of the command say so: that is when the camera module came for a newer kernel than the one that runs. Then start **DeskCam** from your list of apps. It runs without administrator rights.

If DeskCam says *The DeskCam camera is not installed*, run the command that it names, and restart.

### Uninstall

1. Choose **Quit** in the DeskCam menu.
2. Run:

   ```sh
   sudo apt remove deskcam
   ```

3. Your settings and the list of allowed machines stay. To remove those too:

   ```sh
   rm -r ~/.config/DeskCam
   ```

   If it says that there is no such folder, there were no settings to remove.

Updating from one version to the next has not been tried.

### Build the package yourself

On a Mac with [Bun](https://bun.sh) and a program that runs Linux containers, in a copy of the [source](https://github.com/princemanjee/DeskCam):

```sh
bun run linux:package
```

The package is then in `build/linux`, with a name such as `deskcam_0.9.0~beta.2_amd64.deb`. Copy it to the Ubuntu computer and install it there: `sudo apt install ./deskcam_*_amd64.deb`.

You can also build it on Ubuntu itself. Install [Bun](https://bun.sh) and the packages in [this list](../../linux/Dockerfile), and run `bun run check`. The package is then in `build`. I have done that on an ARM processor only.

## Next

The [Quick Start](quick-start.md) gets your first picture into a call. The [User Guide](user-guide.md) covers the rest.
