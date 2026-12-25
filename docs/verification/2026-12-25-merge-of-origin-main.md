# Merge of `origin/main`, on 2026-12-25: check and e2e

Mac with an M3 Ultra, macOS 27.2.1. The merge of `origin/main` into `fleet/cmd/P1.SS2.SH1.T2`, on top of `027f3a3`. `origin/main` was merged twice: at `e3d350d`, and then at `a89f33f`, which changed the Linux section and the Windows DLL check. `bun run check` on the final merge: 98 Swift and 104 other tests pass. `bun run e2e` on the final merge, 72 seconds (86 on the first merge): 168 checks pass and 2 fail. Both failures are the N12 picker checks (*the second time the picker opens*, and *macOS shows its panel for this app*), the same as before the merge. The receive, camera, send, N5 and full-screen checks all pass, and the receive check that flaked earlier passed again (62 of its own, 0 others).

The N12 failure is still open; see *Promises on the Mac, on 027f3a3* above. (Later the same day it passed: see [P1.SS2.SH1.T6](P1.SS2.SH1.T6.md).)

Then `replayd` (macOS's capture service) was restarted with `killall replayd`, as the owner approved, and macOS started it again at once (new process). `bun run e2e` was run again, 72 seconds: the same 168 checks pass and the same two N12 checks fail. The restart did not change the picker's behaviour.

On 2026-12-25 `replayd` was restarted a second time, as the owner's decision D2 approved (the first restart had already replaced pid 87835 with 76226; the second replaced 76226 with 79196). `bun run e2e`, 85 seconds: again 168 checks pass and the same two N12 checks fail.
