# ADR 1: C++, Windows.Graphics.Capture and the Media Foundation virtual camera

Status: accepted, 2026-12-23

## Decision

1. **C++20 with C++/WinRT**, built with CMake and the C++ build tools for Windows, version 2022.
2. **Windows.Graphics.Capture** for windows and monitors.
3. **`MFCreateVirtualCamera`** (session lifetime, current user) with our own Media Foundation media source DLL. There is no DirectShow filter unless a target app is shown not to see this camera.
4. The app sends finished **NV12 frames through shared memory** to the DLL.

## Why

**C++ over Rust.** Both can do it. The DLL is a set of hand-written COM classes loaded into a Windows service, and Microsoft's headers, samples and documentation for that are all C++. The build tools and SDK are already on the owner's machine; Rust is not. The memory-safety gain would be small, as almost every call in this program is a Windows API call.

**The virtual camera API over DirectShow.** The camera appears to both Media Foundation and DirectShow apps, disappears with the process that made it, and needs no driver.

**The app captures, the DLL only delivers.** The DLL runs in the camera service, in session 0 under LOCAL SERVICE, where there is no desktop to capture. Keeping it small also keeps our code in a system service small.

**Shared memory made by the DLL.** Two processes in different sessions need a `Global\` name. Creating one needs a privilege that services have and a normal user process does not, so the DLL creates it and the app opens it. Its access list names only SYSTEM, LOCAL SERVICE and the user who started DeskCam. The DLL never trusts a size or index read from that memory.

**NV12, scaled on the GPU.** The D3D11 video processor does scaling, black bars and colour conversion in one call. NV12 is the format camera apps ask for first.

**One advertised resolution.** The camera offers only the resolution chosen in the tray. Offering both would let each call app decide and make the menu a hint.

## Consequences

- One administrator step per machine: the camera service cannot see per-user COM registration or read files in a user profile. The DLL is copied to `Program Files\DeskCam` and registered in `HKLM`.
- Windows 11 only.
- Changing the resolution re-creates the camera.
