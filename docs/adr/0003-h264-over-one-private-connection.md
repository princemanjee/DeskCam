# ADR 3: The picture travels as H.264 over one TCP connection, on a private network only, and with fixed limits

Status: accepted, 2026-12-24. Written down afterwards, the same day, from the design of P1.SS1.SH1.T3, [protocol.md](../protocol.md), [verification.md](../verification.md) and the code. Where no reason was recorded, it says so.

## Decision

1. **Plain H.264 in a small protocol of our own**, over **one TCP connection**, made with the encoders and decoders that are part of macOS and Windows.
2. **Only on the address in the owner's private network.** The protocol has no encryption of its own.
3. **The receiver decides.** It says whether its camera is in use and in which size, 1280x720 or 1920x1080. The sender records and sends only then.
4. **Delay must not build up.** A picture that cannot leave in time is skipped before it is encoded, never queued.
5. **On a slow link the picture gets coarser.** The sender measures what the link carries and gives the encoder 60 % of it.
6. **Everything is checked before use**, in a fixed order, and has a limit (below).

## Why

The private network already gives encryption and the identity of each machine, which are the hard parts. What was compared, in the design:

| Turned down | Why |
| --- | --- |
| A commercial system for video over a local network | About 100 Mbit/s at 1080p30, not open source, asks for a link and a trademark notice, and does not encrypt its stream (third-party source). The owner then ruled out building on another capture tool, and the Task that followed ruled this out with it. |
| The open standard for calls in a browser | A very large library and connection setup, to solve bad public networks, which is not this case. |
| An open protocol for live video over bad networks | The same H.264 with 120 ms of buffer by default, and two libraries to carry, one of them for encryption. |

**Why skip before encoding.** Each frame builds on the one before, so a frame that was encoded must be sent.

**Why the sender looks into its send buffer.** With the 256 KB buffer as the only limit, about 300 KB of late pictures waited in it when the network stood still. Now it skips above 64 KB.

**Why 60 % and not only skipping.** On a pretended link of 3 Mbit/s with 40 ms each way, skipping alone gave a delay of 1661 ms and 6 new pictures a second; measuring the link gave 96 ms and 17. The encoder had spent the same bits on fewer, larger frames. The share is that low because one frame in which everything changed costs most of a second's bits.

**Why the size is checked in the H.264 itself.** A decoder makes room for what the stream says, and a small crop of a giant picture costs as much as the giant.

## Limits

| Limit | Value | Reason |
| --- | --- | --- |
| Senders at one receiver | 1 | Not recorded. The camera has one picture. |
| Connections held at once, with strangers | 8 | Not recorded |
| Port | 47653 | Not recorded |
| Sizes | 1280x720, 1920x1080 | Those of the camera (ADR 1) |
| Frames | 30 a second | That of the camera |
| Bit rate on a good link | 6 and 10 Mbit/s | The design planned 8 to 12 at 1080p30. In the measured run a busy window took 3.6 to 4.0 and 6.0 to 6.6. |
| Lowest bit rate | 250 kbit/s | "What still gives a picture", by the name of its test |
| One FRAME message | 2 MiB | Not recorded. A larger one is not sent; the bit rate is halved. |
| Silence | PING after 2 s, closed after 6 s | Not recorded |
| HELLO, first answer, question to the owner | 10, 15 and 120 s | Not recorded |
| Trying again | after 1, 2, 4, 8, 16, then every 30 s | Not recorded |

## Consequences

- DeskCam sends nothing without the private network. It must never run over another network, because nothing else encrypts it.
- When the connection dies without a word, the last picture stays for up to 6 seconds before black.
- On a slow link the first second is poor, and the picture stands still for 0.4 to 0.7 s when everything changes at once.
- Through a relay of the private network it is slower. The menus say so. A real relay was never tried.
- A change to a message is a change for both apps. HELLO and CLOSE stay as they are in every later version, so that two versions can say why they part.
- Measured from the Mac's window to the PC's camera on the home network: 51 ms and 56 ms in the middle. The goal in the design was under 150.
