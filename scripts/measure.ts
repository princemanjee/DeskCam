// Measures sending a busy window from the Mac to the camera on the PC. Run it on both, the PC first:
//   PC    bun run measure --mac <ssh name of the Mac> [--height 1080] [--seconds 60] [--allow] [--sleep at]
//                         [--pictures folder] [--raw file]
//   Mac   bun run measure <name of the PC> [--width 1280] [--seconds 60] [--sleep at,seconds]
//                         [--kbits n] [--wait ms] [--break at,seconds]
// --sleep only tells the app what the system would tell it; no computer sleeps. The last three send through a detour
// on the Mac that is slow, late, or broken for a while.
import { join, resolve } from "node:path";

export type Frame = { arrived: number; shown: number; black: boolean }; // Both in ms; shown on the Mac's clock, 0: unreadable.

/** What `deskcam_meter` printed. */
export function read(text: string): { frames: Frame[]; cpu: { at: number; used: number }[] } {
  const frames: Frame[] = [];
  const cpu: { at: number; used: number }[] = [];
  for (const line of text.split(/\r?\n/)) {
    const [kind, at, value, black] = line.split(" ");
    if (kind === "frame") frames.push({ arrived: Number(at) / 1000, shown: Number(value), black: black === "1" });
    if (kind === "cpu") cpu.push({ at: Number(at) / 1000, used: Number(value) });
  }
  return { frames, cpu };
}

/** `ahead`: how far the Mac's clock is ahead of the PC's, in ms. */
export function sum(frames: Frame[], ahead: number) {
  const fresh: { at: number; delay: number }[] = [];
  let last = 0;
  for (const f of frames) {
    if (!f.shown || f.shown === last) continue;
    last = f.shown;
    fresh.push({ at: f.arrived, delay: f.arrived - (f.shown - ahead) });
  }
  const delays = fresh.map((f) => f.delay).sort((a, b) => a - b);
  const part = (p: number) => delays[Math.min(delays.length - 1, Math.floor(delays.length * p))] ?? NaN;
  const gaps = fresh.slice(1).map((f, i) => ({ from: fresh[i]!.at, ms: f.at - fresh[i]!.at }));
  const time = fresh.length > 1 ? (fresh.at(-1)!.at - fresh[0]!.at) / 1000 : 0;
  return {
    pictures: fresh.length,
    perSecond: time ? (fresh.length - 1) / time : 0,
    delay: { median: part(0.5), p95: part(0.95), worst: part(1) },
    gaps: gaps.filter((g) => g.ms > 100),
    unreadable: frames.filter((f) => !f.black && !f.shown).length,
    black: blacks(frames),
    first: fresh[0]?.at ?? NaN,
  };
}

/** The times during which the camera was black. */
function blacks(frames: Frame[]): { from: number; ms: number }[] {
  const out: { from: number; ms: number }[] = [];
  let from: number | undefined;
  for (const f of frames) {
    if (f.black) from ??= f.arrived;
    else if (from !== undefined) {
      out.push({ from, ms: f.arrived - from });
      from = undefined;
    }
  }
  if (from !== undefined) out.push({ from, ms: frames.at(-1)!.arrived - from });
  return out;
}

/** The answer that took the least time says most: the Mac read its clock somewhere in the middle of it. */
export function ahead(answers: { asked: number; mac: number; got: number }[]): { ms: number; within: number } {
  const best = answers.reduce((a, b) => (b.got - b.asked < a.got - a.asked ? b : a));
  return { ms: best.mac - (best.asked + best.got) / 2, within: (best.got - best.asked) / 2 };
}

/** The clock that the meter uses, in ms. Date.now() counts whole milliseconds only. */
async function pcClock(): Promise<() => number> {
  const { dlopen, FFIType, ptr } = await import("bun:ffi");
  const { symbols } = dlopen("kernel32.dll", { GetSystemTimePreciseAsFileTime: { args: [FFIType.ptr], returns: FFIType.void } });
  const time = new BigUint64Array(1);
  return () => {
    symbols.GetSystemTimePreciseAsFileTime(ptr(time));
    return Number(time[0]! / 10n - 11644473600000000n) / 1000;
  };
}

async function compareClocks(mac: string): Promise<{ ms: number; within: number }> {
  const now = await pcClock();
  const p = Bun.spawn(["ssh", mac, "python3 -uc 'import sys,time\nfor l in sys.stdin: print(time.time()*1000)'"], { stdin: "pipe", stdout: "pipe" });
  const lines = p.stdout.pipeThrough(new TextDecoderStream()).getReader();
  const answers = [];
  for (let i = 0; i < 100; ++i) {
    const asked = now();
    p.stdin.write("\n");
    await p.stdin.flush();
    const { value, done } = await lines.read();
    if (done) break;
    answers.push({ asked, mac: Number(value), got: now() });
  }
  p.stdin.end();
  if (!answers.length) throw new Error(`no answer from ${mac} over ssh`);
  return ahead(answers);
}

async function onThePC(words: string[]) {
  const take = (name: string) => (words.includes(name) ? words.splice(words.indexOf(name), 2)[1] : undefined);
  const mac = take("--mac"), raw = take("--raw");
  if (!mac) throw new Error("say --mac <ssh name of the Mac>: the two clocks are compared over ssh");
  const before = await compareClocks(mac);
  const p = Bun.spawn([join(resolve(import.meta.dir, ".."), "build", "deskcam_meter.exe"), ...words], { stdout: "pipe", stderr: "inherit" });
  let text = "";
  for await (const part of p.stdout.pipeThrough(new TextDecoderStream())) {
    if (!text) console.log("The camera is open. Start `bun run measure <name of this PC>` on the Mac now.");
    text += part;
  }
  if (await p.exited) process.exit(1);
  if (raw) await Bun.write(raw, text);
  const after = await compareClocks(mac);
  const { frames, cpu } = read(text);
  const start = frames[0]?.arrived ?? 0;
  const s = sum(frames, (before.ms + after.ms) / 2);
  const ms = (v: number) => `${v.toFixed(0)} ms`;
  const spans = (list: { from: number; ms: number }[]) =>
    list.length ? list.map((g) => `${ms(g.ms)} at ${((g.from - start) / 1000).toFixed(1)} s`).join(", ") : "none";
  console.log(`clocks: the Mac's is ${before.ms.toFixed(1)} ms ahead (after: ${after.ms.toFixed(1)}), known to ${Math.max(before.within, after.within).toFixed(1)} ms`);
  console.log(`new pictures: ${s.pictures}, ${s.perSecond.toFixed(1)} a second; first at ${((s.first - start) / 1000).toFixed(1)} s; clock not readable in ${s.unreadable}`);
  console.log(`delay, window to camera: median ${ms(s.delay.median)}, 95 % under ${ms(s.delay.p95)}, worst ${ms(s.delay.worst)}`);
  console.log(`more than 100 ms without a new picture: ${spans(s.gaps)}`);
  console.log(`black: ${spans(s.black)}`);
  const live = cpu.filter((c) => c.at > s.first + 1000 && c.at < (frames.findLast((f) => f.shown)?.arrived ?? 0));
  if (live.length > 1)
    console.log(`DeskCam's processor time while receiving: ${(((live.at(-1)!.used - live[0]!.used) / (live.at(-1)!.at - live[0]!.at)) * 100000).toFixed(0)} % of one core`);
}

if (import.meta.main) {
  const words = process.argv.slice(2);
  if (process.platform === "darwin") {
    const bin = Bun.spawnSync(["swift", "build", "--package-path", join(import.meta.dir, "../mac"), "-c", "release", "--show-bin-path"]).stdout.toString().trim();
    const p = Bun.spawn([join(bin, "e2e"), "--measure", ...words], { stdout: "inherit", stderr: "inherit" });
    process.exit(await p.exited);
  }
  await onThePC(words);
}
