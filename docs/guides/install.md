# Install

[Quick Start](quick-start.md) | **Install** | [User Guide](user-guide.md) | [Developer Guide](developer-guide.md)

![Artwork: an open box of frosted glass with a teal disc above it.](../../site/img/guide-install.webp)

How to install, update and remove DeskCam, and what the security warnings mean.

| | Windows 11 | Mac |
| --- | --- | --- |
| What you get | A camera named **DeskCam** for your call apps | The picture in a preview. **It is not a camera.** |
| Can show | A window, a monitor or a camera of this PC | A window, a monitor or a camera of this Mac |
| Needs | Windows 11 on an x64 processor | macOS 15.2 or later, Apple silicon |
| Sends to and receives from your other computers | Yes | Yes |
| Administrator | Once, to add the camera | No |
| Permissions | Camera access for desktop apps must be on | None for a window or a monitor: your pick is the permission. For a camera, macOS asks once. |

To [send the picture from one computer to another](user-guide.md#between-your-computers), both also need [Tailscale](https://tailscale.com/download), signed in as the same user. For the camera alone you do not need it.

The Mac app has been tried on macOS 27.2.1 only.

- [Before you start](#before-you-start)
- [Windows 11](#windows-11)
- [Mac](#mac)

## Before you start

DeskCam has no signing certificate for Windows and is not notarised by Apple. Windows and macOS therefore warn you, and they are right to: they cannot tell you who made the file.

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

- **Build it yourself** from the source: see the [Developer Guide](developer-guide.md#build).

## Windows 11

### Install

1. Download the Windows zip from the [releases page](https://github.com/princemanjee/DeskCam/releases).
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

1. Download the Mac zip from the [releases page](https://github.com/princemanjee/DeskCam/releases) and open it.
2. Drag **DeskCam** to your Applications folder.
3. Open it, and allow it as described below.

### What macOS says

macOS checks whether Apple has notarised an app that you downloaded. DeskCam is not notarised, so the first time macOS does not open it, and says that it cannot verify the app. If you trust the file:

1. Open DeskCam once and close the warning. Do not move the app to the Trash.
2. Open **System Settings > Privacy & Security** and scroll down to **Security**.
3. Click **Open Anyway** for DeskCam. The button is there for about an hour after you tried to open the app.
4. Confirm, and enter your login password.

macOS remembers this, and DeskCam opens normally from then on. Expect to do it again for a new version. Apple describes the same steps in [Open a Mac app from an unknown developer](https://support.apple.com/guide/mac-help/open-a-mac-app-from-an-unknown-developer-mh40616/mac).

After that, macOS asks for no permission to show a window or monitor. You pick it in Apple's own picker, and that pick is the permission. The first time you choose a camera, macOS asks whether DeskCam may use it, and it may ask once more after an update. While DeskCam records a window or monitor, macOS shows its purple sharing button in the menu bar and on the window.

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

## Next

The [Quick Start](quick-start.md) gets your first picture into a call. The [User Guide](user-guide.md) covers the rest.
