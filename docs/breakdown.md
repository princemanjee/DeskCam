# The work that was done

Epic, features, sprints, Tasks and work items, written from the finished work. The reasons are in [history.md](history.md), and what is left in [unfinished.md](unfinished.md).

The Task ids are the real ones; commits and branches name them. In the plan all ten hung in one *Default feature* and one *Default sprint*. **The features, sprints and work items here were named afterwards.** T1 is short for P1.SS1.SH1.T1, and T1.W1 is its first work item.

All ten Tasks are done.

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

**Sprint: on GitHub, private**

**T4. Put DeskCam on GitHub.** Merge `14a24f8`. The repository itself was made by the First Mate, without a commit.

| Item | Work | Commit |
| --- | --- | --- |
| T4.W1 | The page, the script that builds and publishes it, its tests, `docs/pages.md` | `4af2dbc` |

T6.W3 and T6.W4 below also belong to this feature.

### Feature 4: the Mac app

**Sprint: design**

**T3. Design: DeskCam on the Mac, and sending the picture between machines.** No commit: the agent could only read, and its text was kept outside the repository. Its reasons are in [ADR 2](adr/0002-mac-app-without-permissions.md) to [ADR 5](adr/0005-two-apps-one-protocol.md). It also covers features 5 to 7.

**Sprint: the local app**

**T5. DeskCam for Mac, local app.** Merge `6aab245`.

| Item | Work | Commit |
| --- | --- | --- |
| T5.W1 | Frame geometry, drawing, 30 frames a second, tested | `9e0fd2e` |
| T5.W2 | Menu bar app, picker, capture, title bar, preview, build script, the end-to-end test | `828d6fc` |
| T5.W3 | The title bar from macOS's sharing button, so no Accessibility permission | `3c00112` |
| T5.W4 | Capture pauses while picking; README, spec, ADR 2, Try it results | `7b619c3` |

### Feature 5: the protocol between machines

**Sprint: written before either side**

**T6. One written protocol and sample messages.** Merge `37fb7b8`.

| Item | Work | Commit |
| --- | --- | --- |
| T6.W1 | `docs/protocol.md`, the samples, their generator and test; README and site say that the camera was seen in a call app | `3a18355` |
| T6.W2 | What a renamed Tailscale field would do; Try it results | `01eff4e` |
| T6.W3 | `pages:build` and `pages:publish` become `site:build` and `site:publish` | `68edb8b` |
| T6.W4 | More time for the tests of the site | `4c69a5c` |

### Feature 6: the Mac sends

**Sprint: both sides at the same time** (with feature 7)

**T8. The Mac sends its picture to the PC.** Merge `3d0ae04`.

| Item | Work | Commit |
| --- | --- | --- |
| T8.W1 | Reads and writes the messages, checked against the samples | `56c688b` |
| T8.W2 | The sender, its connection, encoder and identity check, and a test receiver | `9d87719` |
| T8.W3 | *Send to* and *Stop sending* in the menu, their end-to-end test, `try:send` | `9778ae8` |
| T8.W4 | README, spec and protocol; the end-to-end parts run one after the other | `64e3b4e` |
| T8.W5 | Try it results | `447b89b` |

### Feature 7: the PC receives

**Sprint: both sides at the same time** (with feature 6)

**T7. The PC receives a picture and shows it as the DeskCam camera.** Merge `ba6e5c8`.

| Item | Work | Commit |
| --- | --- | --- |
| T7.W1 | Reads and checks the messages; judges who is at the other end | `fc08384` |
| T7.W2 | Listener, approval, decoder, tray switch, the test sender | `b55db89` |
| T7.W3 | End-to-end tests in the real app; a source picked while receiving keeps the camera; docs | `52952bf` |
| T7.W4 | A machine replaces its own old connection; `try:receive` for the real Mac. In a merge of `main`. | `be9a06b` |
| T7.W5 | `try:receive` stays until the test copy quits | `a3c6c61` |
| T7.W6 | Try it results with the real Mac, and one picture | `a642a68` |

### Feature 8: the real link

**Sprint: the first real run**

**T9. The first real Mac-to-PC run, Mac side.** Merge `9be2dd8`.

| Item | Work | Commit |
| --- | --- | --- |
| T9.W1 | The end-to-end test looks for a title bar in every received picture; windows without buttons documented | `c0e6663` |
| T9.W2 | A late tick no longer crashes the sender tests | `889ac74` |
| T9.W3 | Try it results of both runs | `07b47c8` |
| T9.W4 | Where the gap was | `a8d3328` |

**Sprint: rough edges**

**T10. Rough edges of sending from the Mac to the PC.** Merge `78ed455`.

| Item | Work | Commit |
| --- | --- | --- |
| T10.W1 | `bun run measure`: a busy window, a meter on the PC, a detour that is slow or broken | `1e3a152` |
| T10.W2 | A bit rate that follows the link, no gap at the start, no picture of before a pause | `5e286b5` |
| T10.W3 | Results with a busy picture, and how to measure | `9937c92` |

## Tags to fork from

Proposals only; none was created. Each is the first commit on `main` with the whole feature.

| Tag | Commit | What you get |
| --- | --- | --- |
| `f1-windows-camera` | `c4171f9` | A window or monitor as a camera on Windows, whole windows, no network |
| `f2-hide-title-bar` | `ed688e8` | The same without title bars: the whole Windows app before the site, the Mac and the network |
| `f3-site` | `14a24f8` | The same with the page and its publish script |
| `f4-mac-app` | `6aab245` | And the Mac app with its preview, no network |
| `f5-protocol` | `37fb7b8` | And the written protocol with its samples, used by no app yet |
| `f6-mac-sends` | `3d0ae04` | And a Mac that sends; nothing on Windows receives |
| `f7-pc-receives` | `ba6e5c8` | And a PC that receives: the whole path from Mac to PC |
| `f8-real-link` | `78ed455` | And a picture that keeps up on slow links, measured between real machines |

The commit just before each feature is in [history.md](history.md#choose-a-commit).

## Every commit on main

Up to `def6038` there are 105: 35 with work, 13 merges and 57 that only touch the plan.

**Work:** the 34 in the tables above that are not merges, and `9bd2d52`, which started the repository with a README, before any Task.

**Merges:**

| Merges | What |
| --- | --- |
| `14a24f8`, `6aab245`, `37fb7b8`, `3d0ae04`, `ba6e5c8`, `9be2dd8`, `78ed455` | T4, T5, T6, T8, T7, T9 and T10 into `main`, in this order |
| `be9a06b` | `main` into T7, with work of its own (T7.W4) |
| `2b44ee0`, `30ef331`, `48fb3a1`, `f03b8b7` | `main` into T8, T9, T10 and T10 again |
| `b2c4e43` | T9 into T10 |

**Plan only:** these change nothing outside `.fleet-plan` and `.fleet-decisions`.

```
087f496 b87f38e 28dc278 a0b5447 ff6aaef 2966629 06b509a 287c257 717cd3c aa312b0 8a0d48e 6fde6eb
15504ef e64c310 3b2b550 a26b220 963f291 adb1a71 d0cc7dd ff4060d 084a4dc 2f09694 1674f01 90feb71
daffa91 2df911f c2d86bc 015ce77 b81d8cc 045231b 44ffdb6 234e9be dd8fd76 dcfda09 1979eef 4ce4703
4c018eb 1f5b0d2 5a0c040 ed96adc fa6ba1e 97ba5f1 0d26e52 addbd2f 7b348c5 a4eaf15 1c146fd e6f1006
32b05e2 d65e661 1a8565b 322c058 cc6989d 9701ec9 e01198a 09c2307 def6038
```

FleetCommand adds such commits all the time. This lists those after `def6038` that did more:

```
git log --oneline --no-merges def6038..main -- . ':!.fleet-plan' ':!.fleet-decisions'
```
