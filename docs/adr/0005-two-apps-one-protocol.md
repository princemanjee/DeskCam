# ADR 5: Two native apps that share a written protocol and its samples, not code

Status: accepted, 2026-12-24. Written down afterwards, the same day, from the design of P1.SS1.SH1.T3, the Task P1.SS1.SH1.T6 and the code.

## Decision

1. **Windows stays C++ (`src/`), the Mac is Swift (`mac/`)**, in one repository.
2. **What they share is written, not linked:** [protocol.md](../protocol.md) and the sample messages in `tests/protocol/samples`.
3. **Every reader must give the same text for every sample.** There are three: C++, Swift, and a small one in TypeScript that belongs to the tests.
4. **The samples come from a generator** (`tests/protocol/generate.ts`), which is written apart from the readers it tests.

## Why

- **Little could be shared.** Capture, encoding, camera, menu and permissions all use other system interfaces on each side.
- **One set of samples for both,** good and bad ones, so that both apps are tested against the same thing. That is what the Task asked for.
- **Samples written by hand, with their expected text,** do not repeat the mistakes of a reader. Changing one random bit in each sample file in turn made the test fail every time.
- **Both sides could be built at the same time.** The Mac's sender (T8) and the PC's receiver (T7) were built in parallel from the document alone. The first recorded run between the two real machines worked: 30 pictures a second for a minute.

Turned down: shared code, for the reason above. No other way was recorded as considered, such as one app in a cross-platform toolkit.

## Consequences

- A change to the protocol is made five times: in the document, the samples, and the C++, Swift and TypeScript readers.
- The samples cannot hold what needs a clock or a live connection: time limits, approval, and dropping frames of before a CAMERA. Each app tests those for itself.
- `bun run check` tests one app only, that of the system it runs on. To be sure of both, run it on Windows and on the Mac.
