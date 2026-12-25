# The shared code on Linux: Try it results, 2026-12-25

L1 of [linux-spec.md](../linux-spec.md). There is no Linux app yet: this is `src/core` and its tests, in an Ubuntu 26.04 container on the Mac (M3 Ultra) (compiler 15.2, Bun 1.5.0).

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. `bun run linux:check` on the Mac passes, with every sample | Pass | On ARM: 17 tests of `core_tests`, 10 of `protocol_tests` and 104 others. The C++ reader and the one in TypeScript both read every sample. |
| 2. `bun run check` on Windows passes as before | Pass | Run afterwards, on Windows 11, on the branch (`878e7f7`): 32 tests of `core_tests`, 10 of `protocol_tests`, 26 of `receiver_tests`, 7 of `source_tests` and 104 others, none failed. |

Also shown:

- **The check can fail.** Before `identity.cpp` was changed, the build stopped at `sscanf_s`. With one letter added to the expected text of one sample, `linux:check` ended with an error.
- **x86-64:** the same tests pass in a container for that processor, which the Mac imitates. `linux:check` itself uses the Mac's own kind, ARM.
- **The Windows part of `src/core` and all of `core_tests`** compile and link with a Windows compiler on Linux, which is not the one that DeskCam is built with. They were not run.
- **The Mac:** `bun run check` passes, 86 Swift and 104 other tests.
- No container or image of these runs is left. The build cache is, and makes the next run quick.

The check for an address in the private network's range is now written without `sscanf_s`. It is a little stricter: a space or a plus sign before a number is refused. New cases in `protocol_tests` cover that.

On Windows the camera DLL is byte for byte the same as before, so DeskCam does not ask for the setup again. `deskcam_source.dll`, each from an empty `build` folder, has SHA-256 `a6ad52ab8df04ceefd193189a78882665e088a05fb58eba2b318a4bb088175c2` on `main` before L1 (`3f172d4`), on the branch (`878e7f7`, built twice) and on `main` after the merge (`ae855a6`). `bun run check` passes on the merged `main` too, with 27 tests of `receiver_tests`: the one more is not from L1.

Not shown: a real Linux computer, and another Linux than Ubuntu 26.04.
