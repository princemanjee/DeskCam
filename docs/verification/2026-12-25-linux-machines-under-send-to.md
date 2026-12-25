# Linux machines under Send to: Try it results, 2026-12-25

L2 of [linux-spec.md](../linux-spec.md). The Windows and Mac apps now list the owner's Linux machines. Done on the Mac (M3 Ultra), with made-up answers from the private network, and on the Windows PC (Windows 11 build 26300) with the same stand-in.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. Mac: a made-up Linux machine of the owner is in the menu, one of another user is not | Pass | `e2e`, in the menu of the real app: *switched-off (offline)* in grey, *test-linux*, *test-receiver*, and nothing else. |
| 1. Windows: the same | Pass | `bun run e2e` on the PC, 19 tests, 0 failed, including `send_a_window_to_another_deskcam`, which opens the real *Send to* menu of the test copy and compares its lines with *test-linux*, *- test-mac (offline)*, *test-receiver*. The owner's own DeskCam was running during the run and was not touched. |

Also shown:

- **The tests can fail.** Before the change, the new cases failed on the Mac and on Linux, because the owner's Linux machine was missing.
- `bun run check` on the Mac, with `main` merged in: 111 Swift and 104 other tests pass. `bun run e2e`: all 147 checks, before that merge, which changed nothing in the Mac app.
- `bun run linux:check`, with `main` merged in: 23 tests of `core_tests`, 11 of `protocol_tests`, 10 of `composer_tests`, 4 of `device_tests` and 104 others pass. Its container and image are removed.

Found on the way: `linux:check` did not build on `main` (`89d0f27`), because the test harness (`tests/check.h`) had come to use `sscanf_s`, which exists only on Windows. It now reads "2/3", every third test from the second on, without it. That was tried on the Mac.

- On Windows, with `main` merged in (`adf0c59`): `bun run check` passes, 106 bun tests and every C++ suite with 0 failed. `bun run e2e`: 19 tests, 0 failed.

Not shown: whether the camera DLL is still byte for byte the same on Windows; a real Linux machine in the list, as the owner's network has none; sending to one, for which there is no app yet.

Not shown: a real Linux computer, and another Linux than Ubuntu 26.04.
