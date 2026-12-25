# The downloads of 0.9.0-beta.1: Try it results, 2026-12-25

Made with `bun run release` on the PC (Windows 11, build 26300) and on the Mac (M3 Ultra, macOS 27.2.1), each from a clean checkout. `bun run check` passed in both checkouts. Nothing was published.

| Try it | Result | How it was shown |
| --- | --- | --- |
| 1. Unpack the Windows zip in an empty folder and run it as a test copy | Pass | Five of the end-to-end tests drove the unpacked `DeskCam.exe` and read its real camera: a window from choosing to quitting, About, sending, receiving, and a test camera as the source. About says *Version 0.9.0-beta.1*. The DLL in the zip is byte for byte the installed one. |
| 1. Unpack the Mac zip in an empty folder and run it as a test copy | Pass, but only that it starts and stays open | Its signature is whole. A copy with another bundle id, signed again for that, was open for 5 seconds, listened on no port, and ended when told to. The screen of the Mac was locked, so its menu, picker and About were not looked at. |
| 2. The hashes match | Pass | `Get-FileHash` and `sha256sum` on the PC, `shasum` on the Mac, and the Mac's zip again after it was copied to the PC. |

In the first run of the sending test only 76 of 90 pictures were new, and it asks for more than 80. The next three runs had 86 or 87. The cause was not looked for; the PC was busy with other work.

Found on the way: both programs named the folder they were built in, with the name of the user. Fixed, and `bun run release` now stops when one does.

Not tested: a zip downloaded with a browser, and so the warnings of Windows and macOS; the first setup on a PC that never had DeskCam; and the whole of `bun run e2e` on these builds.
