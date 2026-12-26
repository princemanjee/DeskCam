# Sending the picture between machines: protocol, version 1

One DeskCam sends its picture to another DeskCam of the same owner. This page is all that is needed to build either side. Any DeskCam may be either side, or both at once: Receive and Send are two switches. The picture that a machine sends is always that of its own source, never one that it received.

- The **sender** has the window, monitor or camera that is shown. It opens the connection.
- The **receiver** has the camera (or a preview). It listens.

```
sender                                     receiver
capture > H.264  -- one TCP connection -->  H.264 > camera
                  private network only
```

"Must" is a rule the other side may rely on. The samples in [`tests/protocol/samples`](#samples) show every rule, met and broken.

## 1. Consent

1. **Send and Receive are two switches. Both are off** when DeskCam starts, also after a restart or a crash. Their state is never written to disk.
2. While Receive is off, nothing listens. While Send is off, nothing connects.
3. The sender's owner picks the machine to send to. DeskCam never picks one.
4. A new sending machine must be [approved once](#5-approval) on the receiver.
5. While sending, the sender's icon changes, and its menu names the other machine and offers **Stop sending**.
6. The sender captures only while the receiver says its camera is in use.

## 2. The connection

| | |
| --- | --- |
| Transport | One TCP connection, IPv4, with `TCP_NODELAY` |
| Receiver's address | This machine's IPv4 address in the private network, from the list of addresses under `Self` (section 3). It must be inside `100.64.0.0/10`. **Never** `0.0.0.0`, `::`, a LAN address or loopback. |
| Port | 47653 |
| Encryption | The private network's. The protocol adds none, so it must never run over another network. |

- If that address changes or goes away, the receiver closes its socket and listens again when there is one.
- The receiver serves one sender at a time. While it has one, or is asking about one, it checks the identity of any other and then closes with reason 5.
- **A new connection of the same machine** (the same `Node.StableID`) takes the place of its old one, which is closed with reason 5. After a break in the network the sender may be back before the receiver has noticed, and reason 5 would make it give up.
- Windows Firewall: the private network's program adds its own rule for its address, on private and domain networks. If Windows still asks about DeskCam and the owner declines, Windows blocks it, and senders only see that nobody answers.

## 3. The identity check

**Both sides** check who is at the other end, with the command of the private network's program on their own machine, before they write a byte. What the other end says about itself is never used.

Start the command by its full path, not through `PATH`, without a shell, and give it 5 seconds:

- Windows: in the program's folder under `%ProgramFiles%`.
- Mac: inside the program's app, or where the owner installed it. That program is the app and the command in one, and a variable of its environment makes it the command. *Tried with 1.106.3: the same fields as on Windows.*
- Linux: in `/usr/bin`, where the program's package puts it. An ordinary user may ask both questions. *Tried with 1.106.3, but only without a login: no machine was seen in its answers.*

The documents do not name the program. Its name, the full paths and that variable are in the code: search `src/app`, `mac/Sources` and `linux/src` for `whois`. `src/core/identity.cpp` reads the answers and has the name of every field.

```
<command> status --json
<command> whois --json --proto tcp <address>:<port>      the other end, as the socket gives it
```

Go through this list in order. The first line that does not hold refuses the connection:

| # | Must hold | Otherwise |
| --- | --- | --- |
| 1 | In `status`: `BackendState` is `"Running"`; `Self.ID` and `Self.UserID` are there | Not running (the samples have a name for it that ends in `-off`) |
| 2 | `Self.Tags` is missing or empty: a tagged machine belongs to no user | `self-tagged` |
| 3 | `whois` ended with exit code 0; `Node.StableID`, `Node.User` and `UserProfile.ID` are there and not 0; `Node.Addresses` has the other end's address with `/32` | `unknown` |
| 4 | `Node.StableID` is not `Self.ID` | `this-machine` |
| 5 | `Node.Tags` is missing or empty | `tagged` |
| 6 | `Node.Sharer` is missing or 0 | `shared` |
| 7 | `Node.User` and `UserProfile.ID` both equal `Self.UserID` | `other-user` |

No answer in time, an answer that is not JSON, or a field of another type counts as missing, so it refuses.

- **User ids are 64 bit integers.** Do not read them as doubles, as many JSON readers do (JavaScript, `Windows.Data.Json`): two different users could then look equal. A sample tests this.
- **A refused connection is closed without a byte.** A stranger does not learn that DeskCam is there.
- Do the check again every 60 seconds and after the machine wakes. If it fails, close at once.
- For names on screen, use `Node.ComputedName`. It is only a name: compare `Node.StableID`.

To list the machines to send to, the sender takes from `status` every `Peer` whose `UserID` is `Self.UserID`, without `Tags` or `ShareeNode`, whose `OS` is `windows`, `macOS` or `linux`. `Online` says whether it can be reached now. While connected, an empty `CurAddr` with a `Relay` or `PeerRelay` means the traffic is relayed, which is slower; the menu should say so.

**What this does not protect against:** another program or another person using one of the owner's own machines. The private network knows machines, not programs. A machine that forwards other people's traffic into it (a subnet router) can speak for them too: do not approve one.

*Seen on Windows with version 1.106.3 of the program:* all fields above except `Tags`, `Sharer` and `ShareeNode`, on three machines of one user; `whois` for loopback, a LAN address or an unused address ends with exit code 1 and `peer not found`. `Tags`, `Sharer` and `ShareeNode` are left out when empty; that comes from the program's source of that version (`Node` in `tailcfg/tailcfg.go`, `PeerStatus` in `ipn/ipnstate/ipnstate.go`), as that network has no such machine. The program warns that this output can change between versions. If a field that must be there goes missing, the check refuses. If `Tags` or `Sharer` got another name, lines 5 and 6 would no longer see it, and only line 7 and the approval would be left: look at both names again when the program changes its output.

## 4. Order of events

```
sender                          receiver
  connect ------------------------>
  identity check                identity check
  HELLO -------------------------->
                         <------ WAIT       only if this machine is not approved yet
                         <------ WELCOME
                         <------ CAMERA     at once, and again at every change
  FRAME (key) -------------------->         only while the camera is in use
  FRAME, FRAME, ... -------------->
                         <------ KEY        when it cannot go on without a key frame
  PING -------------------------->
                         <------ PING       each side, when it has been silent
  CLOSE <-------- either side ---------->
```

| Time limit | |
| --- | --- |
| HELLO after the connection | 10 seconds, then the receiver closes without a byte |
| First answer after HELLO | 15 seconds, then the sender closes with reason 7 |
| Approval | 120 seconds, then the receiver closes with reason 4 |
| Silence | After HELLO, a side that has written nothing for 2 seconds writes PING. A side that has read nothing for 6 seconds closes with reason 7; the sender counts from the first answer. |

Every byte that arrives ends the silence, also a part of a large FRAME.

## 5. Approval

After HELLO the receiver looks up the sender's `Node.StableID` in its list of approved machines.

- **In the list:** WELCOME.
- **Not in the list:** WAIT, and the receiver asks its owner: *"Let `ComputedName` send its picture to this machine?"* **Allow** adds it and sends WELCOME. **Refuse** closes with reason 3, and that machine is not asked about again until Receive is next switched on. The safe answer is the default.

The list holds `Node.StableID`, `Self.UserID` and the name for showing. It is stored for the current user of the computer. An entry counts only while `Self.UserID` is the same. The owner can see the list and remove a machine; if it is connected, it is closed with reason 3.

Approval lets a machine send **when Receive is on**. It does not turn Receive on.

## 6. Messages

All numbers are unsigned and **little-endian**. Every message is a header and a body:

| Header byte | Size | |
| --- | --- | --- |
| 0 | 1 | Type |
| 1 | 3 | Reserved, 0 |
| 4 | 4 | Length of the body |

| Type | Name | From | Body length |
| --- | --- | --- | --- |
| 1 | HELLO | sender | 8 |
| 2 | WAIT | receiver | 0 |
| 3 | WELCOME | receiver | 4 |
| 4 | CAMERA | receiver | 8 |
| 5 | FRAME | sender | 21 to 2,097,152 (2 MiB) |
| 6 | KEY | receiver | 0 |
| 7 | PING | both | 0 |
| 8 | CLOSE | both | 4 |

**HELLO** - the first message on the connection

| Byte | Size | |
| --- | --- | --- |
| 0 | 4 | `DCAM` in ASCII: `44 43 41 4D` |
| 4 | 2 | Protocol version: 1 |
| 6 | 2 | Reserved, 0 |

**WAIT** - the owner of the receiver is being asked. At most once, and only before WELCOME.

**WELCOME** - the sender is let in

| Byte | Size | |
| --- | --- | --- |
| 0 | 2 | Protocol version: 1 |
| 2 | 2 | Reserved, 0 |

**CAMERA** - what the receiver wants now

| Byte | Size | |
| --- | --- | --- |
| 0 | 2 | Width |
| 2 | 2 | Height |
| 4 | 1 | 1: an app is using the camera (or a preview is open), send frames. 0: send none. |
| 5 | 3 | Reserved, 0 |

The size is 1280x720 or 1920x1080; there is no other. The first message after WELCOME, apart from PING and CLOSE, is CAMERA. The receiver sends it again whenever one of its values changes.

**FRAME** - one picture

| Byte | Size | |
| --- | --- | --- |
| 0 | 8 | Time of capture in microseconds, on any clock of the sender that never goes back. Below 2^63, and larger than in the frame before. |
| 8 | 2 | Width |
| 10 | 2 | Height |
| 12 | 1 | 1: key frame. 0: not. |
| 13 | 3 | Reserved, 0 |
| 16 | rest | The picture in H.264 (section 7) |

**KEY** - the receiver's decoder needs a key frame. The next frame must be one. The receiver sends at most one KEY a second.

**PING** - still here. It needs no answer.

**CLOSE** - the last message of a side, which then closes the connection. The other side reads nothing after it, and does not answer it. After writing CLOSE, shut down only the sending direction and throw away what still arrives, for at most 1 second. Closing at once with unread data makes TCP reset the connection, and the CLOSE can be lost.

| Byte | Size | |
| --- | --- | --- |
| 0 | 2 | Reason |
| 2 | 2 | Highest protocol version this side speaks |

| Reason | Meaning | May the sender try again by itself? |
| --- | --- | --- |
| 1 | The owner switched it off, or quit DeskCam | No |
| 2 | Other protocol version | No |
| 3 | Not approved | No |
| 4 | Nobody answered the question for approval | No |
| 5 | The receiver already has a sender | No |
| 6 | A message broke the rules | No |
| 7 | The other side was silent too long | Yes |
| 8 | Encoding or decoding failed | No |
| 9 | This machine is going to sleep | Yes |
| other | Unknown; show the number | No |

A connection that ends without CLOSE after WELCOME counts as reason 7. Before WELCOME, or when nobody answers the first time, the sender says that the other machine refused, is off or does not have Receive on, and does not try again. "Yes" means: while Send stays on, after 1, 2, 4, 8, 16 and then every 30 seconds. After "No" the sender switches Send off and says why.

### Other versions

The header, HELLO and CLOSE stay as they are in every later version, so any two versions can tell each other why they part. A receiver that does not speak the version in HELLO closes with reason 2 and its own highest version. A later sender may then connect again with that version.

## 7. The picture

H.264, 8 bit, 4:2:0, whole frames (no fields), profile Baseline, Main or High, in Annex B form: each unit after a start code, `00 00 00 01` or `00 00 01`. The data begins with a start code.

| | Units, in this order |
| --- | --- |
| Key frame | one type 7 (SPS), one type 8 (PPS), one or more type 5 (IDR) |
| Other frame | one or more type 1 |
| Anywhere | type 6, 9 and 12; the receiver may drop them |

- Colours are BT.709, video range. The receiver assumes this, whatever the stream says.
- **No B pictures.** Frames are in the order they are shown.
- The SPS has no scaling matrix, no picture order count type 1 and no lossless mode, and at most 16 reference frames.
- **No long-term reference pictures.** A sender must not use them, and a receiver does not check it. OpenH264 2.6.0, with which Linux decodes, follows them wrongly: the picture smears from the third frame on, and no error comes. The Mac's encoder uses them unless it is told to keep one reference picture (`kVTCompressionPropertyKey_ReferenceBufferCount`).
- The size in the SPS after cropping is the size in the message. Before cropping it is 1280x720 or 1920x1088.
- At most 30 frames a second. On a good link the Mac allows 10 Mbit/s at 1920x1080 and 6 at 1280x720; a busy window of small text then takes 6 to 8 and about 4, and stays sharp.

Notes for the encoders:

- **Windows:** encoders already write Annex B. Some write the SPS and PPS only once: that of one graphics card left them out of the second key frame here. The sender then puts its saved copy in front.
- **Mac:** VideoToolbox gives each unit with a 4 byte big-endian length, and the SPS and PPS apart from it (`CMVideoFormatDescriptionGetH264ParameterSetAtIndex`). The sender writes start codes in place of the lengths, with SPS and PPS before a key frame. The receiver does the reverse.
- Set both encoder and decoder to low delay (`kVTVideoEncoderSpecification_EnableLowLatencyRateControl`, `CODECAPI_AVLowLatencyMode`), so that one frame in gives one frame out.

### Sender

- Frames go out only after a CAMERA with "in use" 1, in the size it asks for. **The first frame after every CAMERA with "in use" 1 is a key frame.** So is every frame that changes size.
- A picture that did not change need not be sent again.
- If the source closes, send black. If the owner stops sending, send CLOSE.
- **Do not let delay build up:** if an earlier frame is still waiting to be written, skip the new picture *before* encoding it. A frame that was encoded must be sent, because the next one builds on it. Keep the socket's send buffer small, about 256 KB, or the waiting frames hide in it. Better still, ask how much is in it (`SO_NWRITE` on the Mac) and skip above 64 KB: 256 KB can be ten frames. That number counts what is on the wire too, so on a link with a long round trip add what the link carries in that time, or a distant relay looks slow when it is not.
- **Send less over a slow link.** Skipping alone does not help: the encoder then spends the same bits on fewer, larger frames. Measure what the link carries while much waits on it, and when pictures have to be skipped in that time, give the encoder well under that: 60 %. Raise it again step by step while the link keeps up: the first time after a second, then by half as much again every half second. A link that was slow for ten seconds must not leave the picture coarse for a minute. All three senders do this. It needs an encoder that is told how coarse each picture is, or one frame is as large as the encoder likes. If the encoder of Windows cannot be told, the sender for Windows has the rules of before: it measures the link only while pictures are skipped, and raises by a quarter every 3 seconds.
- **No frame larger than the link carries in a fifth of a second.** A frame in which everything changed can be as large as most of a second's bits, and it is late by itself, however empty the link was. An encoder that keeps to a bit rate does not prevent that. So the sender says how coarse each picture is, by the quantiser of H.264, and makes a frame that is too large again, coarser and as a key frame, before anything of it is sent. While nothing is known of the link, take it for one of 4 Mbit/s: 100 KB a frame. A link may have got slow since it last had much to carry. One exception: a frame that only makes a picture finer that stands still may be half as large again, 0.3 seconds of the link, because nobody waits for the next picture then; and such a picture is sent again until no finer step fits in such a frame, however long that takes, and then no more. On a slow link a page of small text is coarse for ever otherwise. The senders for Linux and the Mac do this; the one for Windows does not yet.
- Get the encoder ready before CAMERA comes. The first one of a program took 0.2 s on the Mac.
- When frames start again after a pause, do not begin with the picture of before the pause: send black until there is a new one.
- A frame over 2 MiB is not sent: lower the bit rate and make a key frame.

### Receiver

- After it sent CAMERA, frames of before may still arrive. It checks them as always, then drops them until a key frame in the wanted size comes.
- Decode every frame, show only the newest, at once. The time stamps are for order and for measuring, not for pacing.
- Before copying a decoded picture, compare the size the decoder gives with the wanted size.
- While the connection lives and no frame comes, the last picture stays. When the connection ends, for whatever reason, the camera turns black and the menu says why.

## 8. Checks before use

Everything from the network is untrusted, also from an approved machine. A reader checks **in this order** and stops at the first error. It then sends CLOSE with reason 6 (reason 2 for `version`) and closes; before a valid HELLO it closes without a byte, except for `version`.

| # | Check | Error |
| --- | --- | --- |
| 1 | The type is known, comes from the other side, and is allowed at this point (below) | `wrong-message` |
| 2 | The 3 reserved bytes of the header are 0 | `reserved` |
| 3 | The length is inside the limits of the type. **Before** making room for the body or waiting for it. | `length` |
| 4 | The connection does not end inside a header or body. Then there is nobody to send CLOSE to. | `cut-short` |
| 5 | HELLO: the four letters | `magic` |
| 6 | HELLO, WELCOME: the version is 1 | `version` |
| 7 | The reserved bytes of the body are 0 | `reserved` |
| 8 | CAMERA: "in use", FRAME: "key frame" is 0 or 1 | `value` |
| 9 | CAMERA, FRAME: 1280x720 or 1920x1080 | `size` |
| 10 | FRAME: the time is below 2^63 and larger than in the frame before | `time` |
| 11 | FRAME: it is a key frame, or there was a frame before it in the same size | `key` |
| 12 | FRAME: the data begins with a start code | `start-code` |
| 13 | FRAME: every unit has 2 or more bytes, a first bit of 0, and a type from section 7. Zero bytes at the end of a unit do not count. | `nal` |
| 14 | FRAME: the units are those of its kind, in order | `key` |
| 15 | Key frame: the SPS can be read and is of the kind in section 7 | `sps` |
| 16 | Key frame: the SPS has the size of the message, before and after cropping | `sps-size` |

Allowed at each point:

| Reader | Until | Allowed |
| --- | --- | --- |
| Receiver | HELLO came | HELLO |
| Receiver | the end | FRAME, PING, CLOSE. FRAME only once the receiver has sent CAMERA with "in use" 1; the samples take that as done. |
| Sender | WAIT or WELCOME came | WAIT, WELCOME, PING, CLOSE |
| Sender, after WAIT | WELCOME came | WELCOME, PING, CLOSE |
| Sender | the first CAMERA came | CAMERA, PING, CLOSE |
| Sender | the end | CAMERA, KEY, PING, CLOSE |

Check 16 matters most: a decoder makes room for what the SPS says, and a small crop of a giant picture costs as much as the giant. The SPS is read up to its cropping fields, after taking the `03` out of every `00 00 03`; [`read.ts`](../tests/protocol/read.ts) does it in about 50 lines.

## Samples

`tests/protocol/samples/` holds what a side reads during one connection, one file per connection. All names, addresses and ids in them are invented.

| Folder | Files | For |
| --- | --- | --- |
| `to-receiver/good`, `to-receiver/bad` | `.bin`: the bytes a sender wrote | the receiver's reader |
| `to-sender/good`, `to-sender/bad` | `.bin`: the bytes a receiver wrote | the sender's reader |
| `identity/good`, `identity/bad` | `.json`: `remote`, the address and port of the other end, and what the two commands answered; `whois` is `null` when it failed | the identity check, both sides |

Beside each is a `.txt` with the exact text a correct reader gives. An app's test reads the sample, writes the same lines and compares. Lines end with one `\n`:

```
hello version=1
wait
welcome version=1
camera size=1280x720 in-use=1
frame time=5000000000 size=1280x720 key=1 data=3635      data: bytes of H.264
key
ping
close reason=1 version=1                                 last line, or
end                                                      the connection ended between two messages, or
error length                                             a name from section 8
```

```
allow id=nPEER11CNTRL name=example-mac                   StableID and ComputedName
refuse other-user                                        a name from section 3
```

The pictures in `to-receiver/good` are real H.264 and can go through a decoder: every pixel is grey, Cb and Cr 128. Y is 138 at 1280x720 and 118 at 1920x1080; in `second-key-frame` it goes from 138 to 118.

- `bun run check` reads every sample with a small reader (`read.ts`, `identity.ts`) and checks that each file is, byte for byte, what the generator makes.
- `bun tests/protocol/generate.ts` writes the samples again. Change a sample there, never by hand.
- Not in the samples, because they need a clock or a live connection: the time limits, approval, and dropping frames of before a CAMERA.
