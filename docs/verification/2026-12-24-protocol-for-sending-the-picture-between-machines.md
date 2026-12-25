# Protocol for sending the picture between machines: Try it results, 2026-12-24

A document, samples and their test. No app sends or receives yet, so nothing here was tried between two machines.

| Step | Result | How it was shown |
| --- | --- | --- |
| 1. A stranger could build either side | Not tested | Judged by its author only. The test's reader was written from the same rules and gives the expected text for all 81 samples. |
| 2. `bun run check` reads every sample | Pass | On Windows, and the samples also from a fresh clone with `core.autocrlf=true`. |
| 3. Change one byte in a sample | Pass | One random bit changed in each of the 162 sample files in turn, bad ones too: the test failed every time. |

- The pictures in the good samples were decoded with a separate video tool: right size, BT.709 video range, one flat grey, no error.
- The H.264 rules were held against real streams in both sizes from four encoders: that of Media Foundation, those of two makes of graphics card, and one in software. All pass, except the second key frame of one graphics card, which has no SPS and PPS; the document tells the sender to add them. VideoToolbox on the Mac was not tried.
- The identity fields were read from the real command of the private network, version 1.106.3 on Windows. A tagged machine, a shared one and one of another user were not there to look at; their samples follow the private network's source.
