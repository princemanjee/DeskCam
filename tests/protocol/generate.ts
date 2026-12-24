// Makes the sample messages of docs/protocol.md.
//   bun tests/protocol/generate.ts     writes tests/protocol/samples/ again
// Every sample is written by hand here together with the text a correct reader must give for it, so the
// samples do not come from the reader they test. The pictures are real H.264, made bit by bit: one flat
// colour, no encoder needed. All names, addresses and ids are invented.
import { mkdirSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";

// Bytes

const cat = (...parts: (Uint8Array | number[])[]) => new Uint8Array(parts.flatMap((p) => [...p]));
const little = (value: number | bigint, bytes: number) =>
  Array.from({ length: bytes }, (_, i) => Number((BigInt(value) >> BigInt(8 * i)) & 255n));
const text = (s: string) => new TextEncoder().encode(s);

/** A copy with the bytes at `at` replaced. */
function patch(bytes: Uint8Array, at: number, ...values: number[]) {
  const copy = bytes.slice();
  copy.set(values, at);
  return copy;
}

// H.264

class Bits {
  private bits = "";
  u(n: number, value: number) {
    this.bits += value.toString(2).padStart(n, "0");
    return this;
  }
  ue(value: number) {
    const b = (value + 1).toString(2);
    this.bits += "0".repeat(b.length - 1) + b;
    return this;
  }
  se(value: number) {
    return this.ue(value > 0 ? 2 * value - 1 : -2 * value);
  }
  /** One NAL unit after a 4 byte start code. */
  nal(head: number): Uint8Array {
    const bits = this.bits + "1";
    const out = [0, 0, 0, 1, head];
    let zeros = 0;
    for (let i = 0; i < bits.length; i += 8) {
      const b = parseInt(bits.slice(i, i + 8).padEnd(8, "0"), 2);
      if (zeros >= 2 && b <= 3) {
        out.push(3);
        zeros = 0;
      }
      zeros = b === 0 ? zeros + 1 : 0;
      out.push(b);
    }
    return new Uint8Array(out);
  }
}

interface Size {
  w: number;
  h: number;
}
const small: Size = { w: 1280, h: 720 };
const large: Size = { w: 1920, h: 1080 };
const blocks = ({ w, h }: Size) => Math.ceil(w / 16) * Math.ceil(h / 16);

/** Constrained Baseline, level 4.0, BT.709 video range, one reference frame, output in decoding order. */
function sps({ w, h }: Size, { coded = { w: Math.ceil(w / 16), h: Math.ceil(h / 16) }, fields = false, profile = 66 } = {}) {
  const b = new Bits().u(8, profile).u(8, 0xc0).u(8, 40).ue(0).ue(0).ue(2).ue(1).u(1, 0);
  b.ue(coded.w - 1).ue(coded.h - 1).u(1, fields ? 0 : 1);
  if (fields) b.u(1, 0);
  b.u(1, 1);
  const right = (coded.w * 16 - w) / 2;
  const bottom = (coded.h * 16 - h) / 2;
  if (right || bottom) b.u(1, 1).ue(0).ue(right).ue(0).ue(bottom);
  else b.u(1, 0);
  // VUI: only the colours.
  b.u(1, 1).u(1, 0).u(1, 0).u(1, 1).u(3, 5).u(1, 0).u(1, 1).u(8, 1).u(8, 1).u(8, 1);
  b.u(1, 0).u(1, 0).u(1, 0).u(1, 0).u(1, 0).u(1, 0);
  return b.nal(0x67);
}

const pps = new Bits().ue(0).ue(0).u(1, 0).u(1, 0).ue(0).ue(0).ue(0).u(1, 0).u(2, 0).se(0).se(0).se(0).u(1, 0).u(1, 0).u(1, 0).nal(0x68);

/** A whole picture in one grey: lighter (Y 138) or darker (Y 118) than the 128 of an empty decoder. */
function idr(size: Size, lighter: boolean) {
  const b = new Bits().ue(0).ue(7).ue(0).u(4, 0).ue(0).u(1, 0).u(1, 0).se(22);
  // Every block is predicted from its neighbours; only the first one adds something.
  b.ue(3).ue(0).se(0).u(2, 1).u(1, lighter ? 0 : 1).u(1, 1);
  for (let i = 1; i < blocks(size); i++) b.ue(3).ue(0).se(0).u(1, 1);
  return b.nal(0x65);
}

/** The picture before it, unchanged. `n` counts from 1 after a key frame. */
const same = (size: Size, n: number) =>
  new Bits().ue(0).ue(5).ue(0).u(4, n).u(1, 0).u(1, 0).u(1, 0).se(0).ue(blocks(size)).nal(0x41);

const keyData = (size: Size, lighter = size === small) => cat(sps(size), pps, idr(size, lighter));

// Messages

const message = (type: number, ...body: (Uint8Array | number[])[]) => {
  const all = cat(...body);
  return cat([type, 0, 0, 0], little(all.length, 4), all);
};
const header = (type: number, length: number) => cat([type, 0, 0, 0], little(length, 4));

const hello = message(1, text("DCAM"), little(1, 2), little(0, 2));
const wait = message(2);
const welcome = message(3, little(1, 2), little(0, 2));
const camera = ({ w, h }: Size, inUse: number) => message(4, little(w, 2), little(h, 2), [inUse, 0, 0, 0]);
const frame = (time: number | bigint, { w, h }: Size, key: boolean, data: Uint8Array) =>
  message(5, little(time, 8), little(w, 2), little(h, 2), [key ? 1 : 0, 0, 0, 0], data);
const key = message(6);
const ping = message(7);
const close = (reason: number, version = 1) => message(8, little(reason, 2), little(version, 2));

// More than 32 bits, as after some hours of uptime.
const t0 = 5_000_000_000;
const t = (n: number) => t0 + Math.round((n * 1_000_000) / 30);
const smallKey = keyData(small);
const largeKey = keyData(large);
const first = frame(t(0), small, true, smallKey);
const second = frame(t(1), small, false, same(small, 1));

const saysHello = "hello version=1";
const says = (n: number, size: Size, isKey: boolean, data: Uint8Array) =>
  `frame time=${t(n)} size=${size.w}x${size.h} key=${isKey ? 1 : 0} data=${data.length}`;
const saysFirst = says(0, small, true, smallKey);
const saysSecond = says(1, small, false, same(small, 1));

// Offsets inside a whole message.
const RESERVED = 1;
const HELLO_MAGIC = 8;
const HELLO_VERSION = 12;
const HELLO_RESERVED = 14;
const FRAME_FLAG = 20;
const FRAME_RESERVED = 21;

type Sample = [name: string, bytes: Uint8Array, ...lines: string[]];

const toReceiver: Sample[] = [
  ["good/720p", cat(hello, first, second, frame(t(2), small, false, same(small, 2)), ping, close(1)),
    saysHello, saysFirst, saysSecond, says(2, small, false, same(small, 2)), "ping", "close reason=1 version=1"],
  ["good/1080p", cat(hello, frame(t(0), large, true, largeKey), frame(t(1), large, false, same(large, 1))),
    saysHello, says(0, large, true, largeKey), says(1, large, false, same(large, 1)), "end"],
  ["good/size-change", cat(hello, first, second, frame(t(2), large, true, largeKey), frame(t(3), large, false, same(large, 1))),
    saysHello, saysFirst, saysSecond, says(2, large, true, largeKey), says(3, large, false, same(large, 1)), "end"],
  ["good/second-key-frame", cat(hello, first, frame(t(1), small, true, keyData(small, false))),
    saysHello, saysFirst, says(1, small, true, keyData(small, false)), "end"],
  ["good/gives-up-waiting", cat(hello, ping, ping, close(1)), saysHello, "ping", "ping", "close reason=1 version=1"],
  ["good/bytes-after-close", cat(hello, close(1), [1, 2, 3]), saysHello, "close reason=1 version=1"],
  (() => {
    // A delimiter, 3 byte start codes, an information unit, and zero bytes after a unit.
    const data = cat([0, 0, 0, 1, 9, 0x10], sps(small).slice(1), [0, 0], pps.slice(1), [0, 0, 1, 6, 5, 1, 0xff, 0x80], idr(small, true).slice(1));
    return ["good/other-start-codes", cat(hello, frame(t(0), small, true, data)), saysHello, says(0, small, true, data), "end"];
  })(),

  ["bad/not-deskcam", text("GET / HTTP/1.1\r\n\r\n"), "error wrong-message"],
  ["bad/hello-magic", patch(hello, HELLO_MAGIC, 0x64), "error magic"],
  ["bad/hello-newer-version", patch(hello, HELLO_VERSION, 2), "error version"],
  ["bad/hello-reserved", patch(hello, HELLO_RESERVED, 1), "error reserved"],
  ["bad/hello-too-long", message(1, hello.slice(8), [0]), "error length"],
  ["bad/hello-twice", cat(hello, hello), saysHello, "error wrong-message"],
  ["bad/frame-before-hello", first, "error wrong-message"],
  ["bad/message-of-the-receiver", cat(hello, camera(small, 1)), saysHello, "error wrong-message"],
  ["bad/unknown-message", cat(hello, message(9)), saysHello, "error wrong-message"],
  ["bad/header-reserved", cat(hello, patch(ping, RESERVED, 1)), saysHello, "error reserved"],
  ["bad/ping-with-body", cat(hello, message(7, [0])), saysHello, "error length"],
  // Only the header: refused at once, without waiting for the rest or making room for it.
  ["bad/frame-too-large", cat(hello, header(5, 2 * 1024 * 1024 + 1)), saysHello, "error length"],
  ["bad/frame-length-negative", cat(hello, header(5, 0xffffffff)), saysHello, "error length"],
  ["bad/frame-too-small", cat(hello, frame(t(0), small, true, new Uint8Array([0, 0, 1, 9]))), saysHello, "error length"],
  ["bad/cut-in-header", cat(hello, first.slice(0, 5)), saysHello, "error cut-short"],
  ["bad/cut-in-frame", cat(hello, first, second.slice(0, -1)), saysHello, saysFirst, "error cut-short"],
  ["bad/frame-reserved", cat(hello, patch(first, FRAME_RESERVED, 1)), saysHello, "error reserved"],
  ["bad/frame-flag", cat(hello, patch(first, FRAME_FLAG, 3)), saysHello, "error value"],
  ["bad/frame-size-zero", cat(hello, frame(t(0), { w: 0, h: 0 }, true, smallKey)), saysHello, "error size"],
  ["bad/frame-size-odd", cat(hello, frame(t(0), { w: 1280, h: 721 }, true, smallKey)), saysHello, "error size"],
  ["bad/frame-size-4k", cat(hello, frame(t(0), { w: 3840, h: 2160 }, true, smallKey)), saysHello, "error size"],
  ["bad/frame-size-mixed", cat(hello, frame(t(0), { w: 1280, h: 1080 }, true, smallKey)), saysHello, "error size"],
  ["bad/time-repeated", cat(hello, first, frame(t(0), small, false, same(small, 1))), saysHello, saysFirst, "error time"],
  ["bad/time-backwards", cat(hello, first, frame(t0 - 1, small, false, same(small, 1))), saysHello, saysFirst, "error time"],
  ["bad/time-negative", cat(hello, frame(1n << 63n, small, true, smallKey)), saysHello, "error time"],
  ["bad/first-frame-not-key", cat(hello, second), saysHello, "error key"],
  ["bad/size-change-without-key", cat(hello, first, frame(t(1), large, false, same(large, 1))), saysHello, saysFirst, "error key"],
  ["bad/key-frame-without-sps", cat(hello, frame(t(0), small, true, cat(pps, idr(small, true)))), saysHello, "error key"],
  ["bad/key-frame-sps-late", cat(hello, frame(t(0), small, true, cat(pps, idr(small, true), sps(small)))), saysHello, "error key"],
  ["bad/key-frame-second-sps", cat(hello, frame(t(0), small, true, cat(sps(small), sps(large), pps, idr(small, true)))), saysHello, "error key"],
  ["bad/key-flag-missing", cat(hello, first, frame(t(1), small, false, smallKey)), saysHello, saysFirst, "error key"],
  ["bad/key-flag-wrong", cat(hello, frame(t(0), small, true, same(small, 1))), saysHello, "error key"],
  ["bad/no-start-code", cat(hello, frame(t(0), small, true, smallKey.slice(4))), saysHello, "error start-code"],
  ["bad/nal-type", cat(hello, first, frame(t(1), small, false, cat(same(small, 1), [0, 0, 1, 0x74, 0x80]))), saysHello, saysFirst, "error nal"],
  ["bad/nal-forbidden-bit", cat(hello, first, frame(t(1), small, false, patch(same(small, 1), 4, 0xc1))), saysHello, saysFirst, "error nal"],
  ["bad/nal-empty", cat(hello, first, frame(t(1), small, false, cat([0, 0, 0, 1], same(small, 1)))), saysHello, saysFirst, "error nal"],
  ["bad/sps-other-size", cat(hello, frame(t(0), small, true, largeKey)), saysHello, "error sps-size"],
  ["bad/sps-crop-of-giant", cat(hello, frame(t(0), small, true, cat(sps(small, { coded: { w: 1000, h: 1000 } }), pps, idr(small, true)))),
    saysHello, "error sps-size"],
  ["bad/sps-fields", cat(hello, frame(t(0), small, true, cat(sps(small, { fields: true }), pps, idr(small, true)))), saysHello, "error sps"],
  ["bad/sps-profile", cat(hello, frame(t(0), small, true, cat(sps(small, { profile: 244 }), pps, idr(small, true)))), saysHello, "error sps"],
  ["bad/sps-cut", cat(hello, frame(t(0), small, true, cat(sps(small).slice(0, 9), pps, idr(small, true)))), saysHello, "error sps"],
];

const saysWelcome = "welcome version=1";
const toSender: Sample[] = [
  ["good/known-machine", cat(welcome, camera(small, 1), ping, close(1)),
    saysWelcome, "camera size=1280x720 in-use=1", "ping", "close reason=1 version=1"],
  ["good/new-machine-approved", cat(wait, ping, ping, welcome, camera(small, 0)),
    "wait", "ping", "ping", saysWelcome, "camera size=1280x720 in-use=0", "end"],
  ["good/new-machine-declined", cat(wait, close(3)), "wait", "close reason=3 version=1"],
  ["good/camera-changes", cat(welcome, camera(small, 0), camera(small, 1), key, camera(large, 1), camera(large, 0)),
    saysWelcome, "camera size=1280x720 in-use=0", "camera size=1280x720 in-use=1", "key", "camera size=1920x1080 in-use=1",
    "camera size=1920x1080 in-use=0", "end"],
  ["good/other-version", close(2, 2), "close reason=2 version=2"],
  ["good/busy", close(5), "close reason=5 version=1"],
  ["good/close-reason-unknown", cat(welcome, camera(small, 1), close(999, 7)),
    saysWelcome, "camera size=1280x720 in-use=1", "close reason=999 version=7"],

  ["bad/not-deskcam", text("SSH-2.0-Example\r\n"), "error wrong-message"],
  ["bad/message-of-the-sender", cat(welcome, camera(small, 1), first), saysWelcome, "camera size=1280x720 in-use=1", "error wrong-message"],
  ["bad/camera-before-welcome", camera(small, 1), "error wrong-message"],
  ["bad/key-before-camera", cat(welcome, key), saysWelcome, "error wrong-message"],
  ["bad/wait-twice", cat(wait, wait), "wait", "error wrong-message"],
  ["bad/welcome-twice", cat(welcome, camera(small, 1), welcome), saysWelcome, "camera size=1280x720 in-use=1", "error wrong-message"],
  ["bad/welcome-other-version", patch(welcome, 8, 2), "error version"],
  ["bad/welcome-reserved", patch(welcome, 10, 1), "error reserved"],
  ["bad/camera-size", cat(welcome, camera({ w: 1920, h: 1088 }, 1)), saysWelcome, "error size"],
  ["bad/camera-in-use", cat(welcome, camera(small, 2)), saysWelcome, "error value"],
  ["bad/camera-reserved", cat(welcome, patch(camera(small, 1), 13, 1)), saysWelcome, "error reserved"],
  ["bad/close-too-short", message(8, little(1, 2)), "error length"],
  ["bad/cut-in-camera", cat(welcome, camera(small, 1).slice(0, 12)), saysWelcome, "error cut-short"],
];

// Identity: the fields the check uses, in the form the tailscale command gives them.

const me = "9007199254740993"; // 2^53 + 1: a reader that keeps ids as doubles takes it for the next one.
const other = "9007199254740992";
const remote = "100.64.0.2:50000";
interface Who {
  self?: string;
  state?: string;
  node?: string;
  user?: string;
  addresses?: string;
  profile?: string;
}
// Text, because JSON.stringify cannot write these numbers.
const status = ({ self = "", state = "Running" }: Who) => `{
    "BackendState": "${state}",
    "Self": { "ID": "nSELF11CNTRL", "UserID": ${me}, "TailscaleIPs": ["100.64.0.1", "fd7a:115c:a1e0::1"]${self} }
  }`;
const whois = ({ node = "", user = me, profile = user, addresses = '"100.64.0.2/32", "fd7a:115c:a1e0::2/128"' }: Who) => `{
    "Node": {
      "StableID": "nPEER11CNTRL",
      "User": ${user},
      "Addresses": [${addresses}],
      "ComputedName": "example-mac"${node}
    },
    "UserProfile": { "ID": ${profile}, "LoginName": "someone@example.com" }
  }`;
const asked = (who: Who, answer = whois(who)) => `{
  "remote": "${remote}",
  "status": ${status(who)},
  "whois": ${answer}
}
`;

const allow = "allow id=nPEER11CNTRL name=example-mac";
const identity: [name: string, json: string, result: string][] = [
  ["good/same-user", asked({}), allow],
  ["good/empty-tags", asked({ node: ',\n      "Tags": [],\n      "Sharer": 0' }), allow],
  ["bad/other-user", asked({ user: other }), "refuse other-user"],
  ["bad/other-profile", asked({ profile: other }), "refuse other-user"],
  ["bad/tagged", asked({ node: ',\n      "Tags": ["tag:example"]' }), "refuse tagged"],
  ["bad/shared", asked({ node: `,\n      "Sharer": ${other}` }), "refuse shared"],
  ["bad/peer-not-found", asked({}, "null"), "refuse unknown"],
  ["bad/empty-answer", asked({}, "{}"), "refuse unknown"],
  ["bad/no-user", asked({ user: "0" }), "refuse unknown"],
  ["bad/other-address", asked({ addresses: '"100.64.0.20/32"' }), "refuse unknown"],
  ["bad/this-machine", asked({}, whois({}).replace("nPEER11CNTRL", "nSELF11CNTRL")), "refuse this-machine"],
  ["bad/self-tagged", asked({ self: ', "Tags": ["tag:example"]' }), "refuse self-tagged"],
  ["bad/tailscale-stopped", asked({ state: "Stopped" }), "refuse tailscale-off"],
];

/** Every sample file: its path under samples/, and its bytes. */
export function samples(): Map<string, Uint8Array> {
  const files = new Map<string, Uint8Array>();
  const add = (path: string, bytes: Uint8Array) => {
    if (files.has(path)) throw new Error(`two samples are named ${path}`);
    files.set(path, bytes);
  };
  for (const [folder, list] of [["to-receiver", toReceiver], ["to-sender", toSender]] as const) {
    for (const [name, bytes, ...lines] of list) {
      add(`${folder}/${name}.bin`, bytes);
      add(`${folder}/${name}.txt`, text(lines.join("\n") + "\n"));
    }
  }
  for (const [name, json, result] of identity) {
    add(`identity/${name}.json`, text(json));
    add(`identity/${name}.txt`, text(result + "\n"));
  }
  return files;
}

export const folder = join(import.meta.dir, "samples");

if (import.meta.main) {
  rmSync(folder, { recursive: true, force: true });
  const files = samples();
  for (const [path, bytes] of files) {
    mkdirSync(dirname(join(folder, path)), { recursive: true });
    writeFileSync(join(folder, path), bytes);
  }
  console.log(`wrote ${files.size} files to ${folder}`);
}
