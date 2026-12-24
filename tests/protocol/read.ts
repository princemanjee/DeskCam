// Reads what one side of a DeskCam connection receives, by the rules of docs/protocol.md, and says what
// it understood: one line per message, then how it ended. The .txt beside every sample is this text.
// It has the checks in the order the document gives them. It is not the app: no network, no decoder.

/** The side that reads: "receiver" gets what a sender wrote, and the other way round. */
export type Side = "receiver" | "sender";

export const VERSION = 1;
export const HEADER_BYTES = 8;
export const FRAME_HEAD_BYTES = 16;
export const MAX_FRAME_BODY = 2 * 1024 * 1024;
export const Type = { hello: 1, wait: 2, welcome: 3, camera: 4, frame: 5, key: 6, ping: 7, close: 8 } as const;

const LENGTH: Record<number, [min: number, max: number]> = {
  [Type.hello]: [8, 8],
  [Type.wait]: [0, 0],
  [Type.welcome]: [4, 4],
  [Type.camera]: [8, 8],
  [Type.frame]: [FRAME_HEAD_BYTES + 5, MAX_FRAME_BODY],
  [Type.key]: [0, 0],
  [Type.ping]: [0, 0],
  [Type.close]: [4, 4],
};

/** Its message is one of the error names in docs/protocol.md. */
export class Refused extends Error {}

function need(ok: boolean, error: string): asserts ok {
  if (!ok) throw new Refused(error);
}

const usableSize = (w: number, h: number) => (w === 1280 && h === 720) || (w === 1920 && h === 1080);

export function read(side: Side, bytes: Uint8Array): string {
  const lines: string[] = [];
  const done = (last: string) => [...lines, last, ""].join("\n");
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const u16 = (at: number) => view.getUint16(at, true);

  let allowed: number[] = side === "receiver" ? [Type.hello] : [Type.wait, Type.welcome, Type.ping, Type.close];
  let last: { time: bigint; size: string } | undefined;

  try {
    for (let at = 0; at < bytes.length; ) {
      need(at + HEADER_BYTES <= bytes.length, "cut-short");
      const type = bytes[at];
      need(allowed.includes(type), "wrong-message");
      need(!bytes[at + 1] && !bytes[at + 2] && !bytes[at + 3], "reserved");
      const length = view.getUint32(at + 4, true);
      const [min, max] = LENGTH[type];
      need(length >= min && length <= max, "length");
      const body = at + HEADER_BYTES;
      at = body + length;
      need(at <= bytes.length, "cut-short");

      switch (type) {
        case Type.hello: {
          need(String.fromCharCode(...bytes.subarray(body, body + 4)) === "DCAM", "magic");
          need(u16(body + 4) === VERSION, "version");
          need(u16(body + 6) === 0, "reserved");
          lines.push(`hello version=${VERSION}`);
          allowed = [Type.frame, Type.ping, Type.close];
          break;
        }
        case Type.wait:
          lines.push("wait");
          allowed = [Type.welcome, Type.ping, Type.close];
          break;
        case Type.welcome:
          need(u16(body) === VERSION, "version");
          need(u16(body + 2) === 0, "reserved");
          lines.push(`welcome version=${VERSION}`);
          allowed = [Type.camera, Type.ping, Type.close];
          break;
        case Type.camera: {
          const [w, h, inUse] = [u16(body), u16(body + 2), bytes[body + 4]];
          need(!bytes[body + 5] && !bytes[body + 6] && !bytes[body + 7], "reserved");
          need(inUse <= 1, "value");
          need(usableSize(w, h), "size");
          lines.push(`camera size=${w}x${h} in-use=${inUse}`);
          allowed = [Type.camera, Type.key, Type.ping, Type.close];
          break;
        }
        case Type.frame: {
          const time = view.getBigUint64(body, true);
          const [w, h, key] = [u16(body + 8), u16(body + 10), bytes[body + 12]];
          need(!bytes[body + 13] && !bytes[body + 14] && !bytes[body + 15], "reserved");
          need(key <= 1, "value");
          need(usableSize(w, h), "size");
          need(time < 1n << 63n && (!last || time > last.time), "time");
          const size = `${w}x${h}`;
          need(key === 1 || last?.size === size, "key");
          checkPicture(bytes.subarray(body + FRAME_HEAD_BYTES, at), key === 1, w, h);
          last = { time, size };
          lines.push(`frame time=${time} size=${size} key=${key} data=${length - FRAME_HEAD_BYTES}`);
          break;
        }
        case Type.key:
          lines.push("key");
          break;
        case Type.ping:
          lines.push("ping");
          break;
        case Type.close:
          return done(`close reason=${u16(body)} version=${u16(body + 2)}`);
      }
    }
  } catch (e) {
    if (e instanceof Refused) return done(`error ${e.message}`);
    throw e;
  }
  return done("end");
}

/** The H.264 data of one frame: Annex B, checked before a decoder sees it. */
export function checkPicture(data: Uint8Array, key: boolean, width: number, height: number) {
  const nals = splitAnnexB(data);
  for (const nal of nals) {
    need(nal.length >= 2 && nal[0] < 0x80 && [1, 5, 6, 7, 8, 9, 12].includes(nal[0] & 31), "nal");
  }
  // Without the extras a key frame is 7 8 5 5..., any other frame 1 1...
  const order = nals.map((nal) => nal[0] & 31).filter((t) => ![6, 9, 12].includes(t)).join("");
  need((key ? /^78+5+$/ : /^1+$/).test(order), "key");
  if (key) checkSps(nals.find((nal) => (nal[0] & 31) === 7)!, width, height);
}

/** Start codes may have 3 or 4 bytes. Zero bytes after a unit belong to nothing. */
function splitAnnexB(data: Uint8Array): Uint8Array[] {
  const starts: number[] = [];
  for (let i = 0; i + 2 < data.length; i++) {
    if (data[i] === 0 && data[i + 1] === 0 && data[i + 2] === 1) {
      starts.push(i + 3);
      i += 2;
    }
  }
  need(starts[0] === 3 || (starts[0] === 4 && data[0] === 0), "start-code");
  return starts.map((start, n) => {
    let end = n + 1 < starts.length ? starts[n + 1] - 3 : data.length;
    while (end > start && data[end - 1] === 0) end--;
    return data.subarray(start, end);
  });
}

/** Refuses every sequence parameter set that is not plain 8 bit 4:2:0 in exactly the announced size. */
function checkSps(nal: Uint8Array, width: number, height: number) {
  // Drop the 03 of every 00 00 03.
  const raw: number[] = [];
  let zeros = 0;
  for (const b of nal.subarray(1)) {
    if (zeros >= 2 && b === 3) {
      zeros = 0;
      continue;
    }
    zeros = b === 0 ? zeros + 1 : 0;
    raw.push(b);
  }

  let pos = 0;
  const bits = (n: number) => {
    let v = 0;
    for (; n > 0; n--, pos++) {
      need(pos >> 3 < raw.length, "sps");
      v = v * 2 + ((raw[pos >> 3] >> (7 - (pos & 7))) & 1);
    }
    return v;
  };
  const ue = (max: number) => {
    let n = 0;
    while (bits(1) === 0) need(++n <= 16, "sps");
    const v = 2 ** n - 1 + bits(n);
    need(v <= max, "sps");
    return v;
  };

  const profile = bits(8);
  need([66, 77, 100].includes(profile), "sps");
  bits(16); // constraint flags, level
  ue(31);
  if (profile === 100) {
    need(ue(3) === 1, "sps"); // 4:2:0
    ue(0); // luma, 8 bit
    ue(0); // chroma, 8 bit
    need(bits(1) === 0, "sps"); // lossless
    need(bits(1) === 0, "sps"); // scaling matrix
  }
  ue(12);
  const order = ue(2);
  need(order !== 1, "sps");
  if (order === 0) ue(12);
  ue(16); // reference frames
  bits(1);
  const codedWidth = (ue(65534) + 1) * 16;
  const codedHeight = (ue(65534) + 1) * 16;
  need(bits(1) === 1, "sps"); // whole frames, not fields
  bits(1);
  const crop = bits(1) ? [ue(65534), ue(65534), ue(65534), ue(65534)] : [0, 0, 0, 0];
  bits(1); // is there a VUI; what is in it does not matter
  // The coded size too: a small crop of a giant picture costs as much as the giant picture.
  need(codedWidth === Math.ceil(width / 16) * 16 && codedHeight === Math.ceil(height / 16) * 16, "sps-size");
  need(codedWidth - 2 * (crop[0] + crop[1]) === width && codedHeight - 2 * (crop[2] + crop[3]) === height, "sps-size");
}
