# ADR 4: Only the owner's own machines, each allowed once, and off at every start

Status: accepted, 2026-12-24. Written down afterwards, the same day, from the design of P1.SS1.SH1.T3, [protocol.md](../protocol.md) and the code. Where no reason was recorded, it says so.

## Decision

1. **Send and Receive are two switches, and both are off at every start**, also after a crash. Their state is never stored.
2. **Both sides ask the private network's program on their own machine who is at the other end**, before they write a byte. Same user, no tag, not shared; whatever is missing or not understood is a refusal.
3. **A stranger gets no answer at all**, not even that DeskCam is there.
4. **A new machine is allowed once on the receiving side.** The safe answer is the default. The owner can remove a machine later.
5. **The identity is asked again** every 60 seconds and after waking.
6. **The sender shows it.** The icon changes, the menu names the other machine and has *Stop sending*.

## Why

- **Off by default:** nothing is to be sent unless it was switched on. The design put "should sending resume after a restart?" to the owner with the advice no. No separate answer is recorded; the owner said "Build" to the design as a whole.
- **The private network's word and not the sender's:** what the other end says about itself proves nothing.
- **Allowed once, on top of the identity:** no reason recorded. If the private network's program ever renamed the fields for tags or sharing, the comparison of users and this approval would be all that is left.
- **User ids as whole 64 bit numbers:** many JSON readers turn them into doubles, and then two different users could look equal. A sample tests it.
- **The private network's command, started by its full path and without a shell:** reason not recorded, neither for this nor for using the command at all.

Turned down: encryption and pairing of our own. Without the private network both would have to be built.

## Consequences

- The private network's program must run on both machines, signed in as the same user.
- It knows machines, not programs or people. Another person at one of the owner's own machines can send.
- A subnet router can speak for the traffic it forwards. Do not allow one.
- The output of its `status --json` and `whois --json` can change between versions. A field that goes missing refuses everybody, which is safe but stops DeskCam. Read with version 1.106.3.
- After every start the owner has to switch on Receive, or choose the machine under Send to, again.
