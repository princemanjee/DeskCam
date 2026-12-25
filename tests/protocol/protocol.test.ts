// Reads every file in tests/protocol/samples. A changed, missing or extra file fails.
import { expect, test } from "bun:test";
import { existsSync, readdirSync, readFileSync, statSync } from "node:fs";
import { join } from "node:path";
import { folder, samples } from "./generate.ts";
import { identify, parse } from "./identity.ts";
import { FRAME_HEAD_BYTES, HEADER_BYTES, MAX_FRAME_BODY, read, type Side } from "./read.ts";

const files = readdirSync(folder, { recursive: true, encoding: "utf8" })
  .map((f) => f.replaceAll("\\", "/"))
  .filter((f) => statSync(join(folder, f)).isFile())
  .sort();
const bytesOf = (file: string) => new Uint8Array(readFileSync(join(folder, file)));
const textOf = (file: string) => readFileSync(join(folder, file), "utf8");
const again = "is not what the generator makes; after a wanted change run: bun tests/protocol/generate.ts";

test("the samples are exactly the files the generator makes", () => {
  const made = samples();
  expect(files).toEqual([...made.keys()].sort());
  const changed = files.filter((f) => !Buffer.from(bytesOf(f)).equals(Buffer.from(made.get(f)!)));
  expect(changed.map((f) => `${f} ${again}`)).toEqual([]);
});

for (const file of files.filter((f) => !f.endsWith(".txt"))) {
  test(file, () => {
    const [group, quality] = file.split("/");
    const wanted = textOf(file.replace(/\.\w+$/, ".txt"));
    const got = group === "identity" ? identify(parse(textOf(file))) : read(group.slice("to-".length) as Side, bytesOf(file));
    expect(got).toBe(wanted);
    expect(/^(error|refuse) /m.test(got)).toBe(quality === "bad");
  });
}

/** The good 720p sample with its first frame filled up to a body of `length` bytes. */
function padded(length: number): Uint8Array {
  const sample = bytesOf("to-receiver/good/720p.bin");
  const helloEnd = HEADER_BYTES + 8;
  const frameEnd = helloEnd + HEADER_BYTES + new DataView(sample.buffer).getUint32(helloEnd + 4, true);
  const out = new Uint8Array(helloEnd + HEADER_BYTES + length);
  out.set(sample.subarray(0, frameEnd));
  new DataView(out.buffer).setUint32(helloEnd + 4, length, true);
  return out;
}

test("a frame may have the largest length and not one byte more", () => {
  expect(read("receiver", padded(MAX_FRAME_BODY))).toEndWith(`key=1 data=${MAX_FRAME_BODY - FRAME_HEAD_BYTES}\nend\n`);
  expect(read("receiver", padded(MAX_FRAME_BODY + 1))).toEndWith("error length\n");
});

test("a good stream cut anywhere is read without a crash", () => {
  const sample = bytesOf("to-receiver/good/720p.bin");
  const whole = read("receiver", sample).split("\n");
  for (let n = 0; n < sample.length; n++) {
    const lines = read("receiver", sample.subarray(0, n)).split("\n");
    expect(["end", "error cut-short"]).toContain(lines.at(-2)!);
    expect(whole.slice(0, lines.length - 2)).toEqual(lines.slice(0, -2));
  }
});

test("docs/protocol.md names every error and refusal in the samples", () => {
  const doc = join(import.meta.dir, "../../docs/protocol.md");
  expect(existsSync(doc)).toBe(true);
  const names = new Set(files.filter((f) => f.includes("/bad/") && f.endsWith(".txt")).map((f) => textOf(f).trim().split(" ").at(-1)!));
  const page = readFileSync(doc, "utf8");
  // The documents name no other product (scripts/names.test.ts), so this one stands there by its ending.
  const inPage = (name: string) => (name === "tailscale-off" ? "-off" : name);
  expect([...names].filter((name) => !page.includes(`\`${inPage(name)}\``))).toEqual([]);
});
