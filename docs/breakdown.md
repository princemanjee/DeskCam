# The work that was done

Epic, features, sprints, Tasks and work items, written from the finished work. The reasons are in [history.md](history.md), and what is left in [unfinished.md](unfinished.md).

The Task ids are the real ones; commits and branches name them. In the plan T1 to T10 hung in one *Default feature* and one *Default sprint*. **The features, sprints and work items here were named afterwards.** T1 is short for P1.SS1.SH1.T1, and T1.W1 is its first work item. P5.T1 is short for P5.SS1.SH1.T1.

All ten Tasks of Epic P1 below are done. Of the later work, only Epic P5 is described here; `git log --first-parent 8110e83..main` lists the rest.

## Epic P1: a window or monitor as a webcam, on Windows and from the Mac

### Feature 1: a window or monitor as a camera, on Windows

**Sprint: the first version**

**T1. DeskCam v1: any window or monitor as a webcam.** On `main` at `c4171f9`, without a merge commit.

| Item | Work | Commit |
| --- | --- | --- |
| T1.W1 | Spec, ADR 1, shared memory, frame geometry, the camera DLL, build script, their tests | `a111014` |
| T1.W2 | Tray app, capture, engine, picker, setup, the end-to-end test | `e2df691` |
| T1.W3 | The camera works from end to end; capture starts again after a resize cut a frame off | `7ac90e4` |
| T1.W4 | The picker refreshes its list and starts its preview from its own queue | `7d90532` |
| T1.W5 | A DLL that is the same from the same source; README | `69cd072` |
| T1.W6 | Try it results | `c4171f9` |

### Feature 2: Hide title bar, on Windows

**Sprint: the picture without its title bar**

**T2. The window's title bar is not in the camera picture.** On `main` at `ed688e8`, without a merge commit.

| Item | Work | Commit |
| --- | --- | --- |
| T2.W1 | Cutting windows to their content, the tray item, the test copy, `tests/capture_tests.cpp` | `47b87ee` |
| T2.W2 | README, spec and Try it results | `ed688e8` |

### Feature 3: repository and site

**Sprint: online, private**

**T4. Put DeskCam in a private repository online.** On `main` at `0a61d3f`, without a merge commit. The repository itself was made apart from the Task.

| Item | Work | Commit |
| --- | --- | --- |
| T4.W1 | The page, the script that builds and publishes it, its tests, `docs/pages.md` | `0a61d3f` |

T6.W3 and T6.W4 below also belong to this feature.

### Feature 4: the Mac app

**Sprint: design**

**T3. Design: DeskCam on the Mac, and sending the picture between machines.** No commit: the agent could only read, and its text was kept outside the repository. Its reasons are in [ADR 2](adr/0002-mac-app-without-permissions.md) to [ADR 5](adr/0005-two-apps-one-protocol.md). It also covers features 5 to 7.

**Sprint: the local app**

**T5. DeskCam for Mac, local app.** Merge `477c00f`.

| Item | Work | Commit |
| --- | --- | --- |
| T5.W1 | Frame geometry, drawing, 30 frames a second, tested | `0b55daf` |
| T5.W2 | Menu bar app, picker, capture, title bar, preview, build script, the end-to-end test | `317f7ff` |
| T5.W3 | The title bar from macOS's sharing button, so no Accessibility permission | `e73382f` |
| T5.W4 | Capture pauses while picking; README, spec, ADR 2, Try it results | `51bc1d5` |

### Feature 5: the protocol between machines

**Sprint: written before either side**

**T6. One written protocol and sample messages.** On `main` at `4034015`, without a merge commit.

| Item | Work | Commit |
| --- | --- | --- |
| T6.W1 | `docs/protocol.md`, the samples, their generator and test; README and site say that the camera was seen in a call app | `be56d0c` |
| T6.W2 | What a renamed field in the private network's answer would do; Try it results | `4f8c0f6` |
| T6.W3 | `pages:build` and `pages:publish` become `site:build` and `site:publish` | `9c338fe` |
| T6.W4 | More time for the tests of the site | `4034015` |

### Feature 6: the Mac sends

**Sprint: both sides at the same time** (with feature 7)

**T8. The Mac sends its picture to the PC.** On `main` at `6e6e344`, without a merge commit.

| Item | Work | Commit |
| --- | --- | --- |
| T8.W1 | Reads and writes the messages, checked against the samples | `8281151` |
| T8.W2 | The sender, its connection, encoder and identity check, and a test receiver | `fbad3fe` |
| T8.W3 | *Send to* and *Stop sending* in the menu, their end-to-end test, `try:send` | `3e70f29` |
| T8.W4 | README, spec and protocol; the end-to-end parts run one after the other | `274c9d9` |
| T8.W5 | Try it results | `6e6e344` |

### Feature 7: the PC receives

**Sprint: both sides at the same time** (with feature 6)

**T7. The PC receives a picture and shows it as the DeskCam camera.** On `main` at `8575c2b`, without a merge commit.

| Item | Work | Commit |
| --- | --- | --- |
| T7.W1 | Reads and checks the messages; judges who is at the other end | `adcef5a` |
| T7.W2 | Listener, approval, decoder, tray switch, the test sender | `a667a60` |
| T7.W3 | End-to-end tests in the real app; a source picked while receiving keeps the camera; docs | `f9df506` |
| T7.W4 | A machine replaces its own old connection; `try:receive` for the real Mac. In a merge of `main`. | `7c90cea` |
| T7.W5 | `try:receive` stays until the test copy quits | `121fdf5` |
| T7.W6 | Try it results with the real Mac, and one picture | `8575c2b` |

### Feature 8: the real link

**Sprint: the first real run**

**T9. The first real Mac-to-PC run, Mac side.** Merge `3f08586`.

| Item | Work | Commit |
| --- | --- | --- |
| T9.W1 | The end-to-end test looks for a title bar in every received picture; windows without buttons documented | `7472bde` |
| T9.W2 | A late tick no longer crashes the sender tests | `2f1785e` |
| T9.W3 | Try it results of both runs | `7be5558` |
| T9.W4 | Where the gap was | `78613f5` |

**Sprint: rough edges**

**T10. Rough edges of sending from the Mac to the PC.** On `main` at `8110e83`, without a merge commit.

| Item | Work | Commit |
| --- | --- | --- |
| T10.W1 | `bun run measure`: a busy window, a meter on the PC, a detour that is slow or broken | `9d31a4c` |
| T10.W2 | A bit rate that follows the link, no gap at the start, no picture of before a pause | `bffa60f` |
| T10.W3 | Results with a busy picture, and how to measure | `8110e83` |

## Epic P5: a camera as the source

### Feature 9: a camera as the source, on Windows and on the Mac

**Sprint: design**

**P5.T1. A camera as a source, in the spec and as a decision.** Merge `81bf559`.

| Item | Work | Commit |
| --- | --- | --- |
| P5.T1.W1 | The spec for both systems, and ADR 7 | `6498e22` |

**Sprint: both systems at the same time**

**P5.T2. Windows: choose an installed camera as the source.** Merge `f606c22`.

| Item | Work | Commit |
| --- | --- | --- |
| P5.T2.W1 | The rules for the format, and a camera that is open only while it is used, with their tests | `5154215` |
| P5.T2.W2 | Cameras in the picker, the menu and the engine; the end-to-end tests | `fac106b` |
| P5.T2.W3 | More time to open a camera that was just plugged in | `6f08b51` |
| P5.T2.W4 | README, spec, guides and Try it results | `59c3e2c`, `232efcb`, `7482561` |

**P5.T3. Mac: choose an installed camera as the source.** Merge `e3d350d`.

| Item | Work | Commit |
| --- | --- | --- |
| P5.T3.W1 | *Choose camera*, the permission, the way into the picture, and made-up cameras for the tests | `cca2934` |
| P5.T3.W2 | The end-to-end test, with the real menu, preview and connection | `410709d` |
| P5.T3.W3 | A message in the preview that can be read over any picture | `10f3150` |
| P5.T3.W4 | README, spec, ADR 7, guide and Try it results | `bd444a7` |

**Sprint: page and guides**

**P5.T4. Page and guides say that a camera can be the source.**

| Item | Work | Commit |
| --- | --- | --- |
| P5.T4.W1 | The page with its artwork, the four guides, README, About, history and this file | `46cc835` |

## Tags to fork from

Created on 2026-12-25, in Task P3.SS1.SH1.T2. Each is the first commit on `main` with the whole feature.

| Tag | Commit | What you get |
| --- | --- | --- |
| `f1-windows-camera` | `c4171f9` | A window or monitor as a camera on Windows, whole windows, no network |
| `f2-hide-title-bar` | `ed688e8` | The same without title bars: the whole Windows app before the site, the Mac and the network |
| `f3-site` | `0a61d3f` | The same with the page and its publish script |
| `f4-mac-app` | `477c00f` | And the Mac app with its preview, no network |
| `f5-protocol` | `4034015` | And the written protocol with its samples, used by no app yet |
| `f6-mac-sends` | `6e6e344` | And a Mac that sends; nothing on Windows receives |
| `f7-pc-receives` | `8575c2b` | And a PC that receives: the whole path from Mac to PC |
| `f8-real-link` | `8110e83` | And a picture that keeps up on slow links, measured between real machines |
| `f9-camera-source` | `f606c22` | And a camera as the source on both, with all other work that was on `main` by then |

The commit just before each feature is in [history.md](history.md#choose-a-commit).

## Every commit on main

Up to `8110e83`, the end of T10, there are 38:

- **35 with work:** the 34 in the tables above that are not merges, and `9bd2d52`, which started the repository with a README, before any Task.
- **3 merges:** `477c00f` (T5 into `main`), `7c90cea` (`main` into T7, with work of its own, T7.W4) and `3f08586` (`main` into T9).

This lists those after it:

```
git log --oneline 8110e83..main
```
