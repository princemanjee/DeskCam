// Measures sending a busy window from one of your computers to another. Run it on the Windows PC; the two clocks are
// compared over ssh. Every way ends with the same report.
//   the PC receives    bun run measure --ssh <name of the other one> [--height 1080] [--there "<command that sends>"]
//   the PC sends       bun run measure --ssh <name of the other one> --to <its name in Tailscale> [--width 1280]
//                                      --there "<command that receives>"
//   both               [--seconds 60] [--port n] [--allow] [--sleep at] [--pictures folder] [--raw file]
//                      [--clock "<command that says the time>"], for another computer without python3
// What --there runs on the other computer, in the folder of the repository, after `bun run build`:
//   a Mac      bun run measure <name of the PC in Tailscale> [--width 1280] [--seconds 60] [--port n] [--sleep at,seconds]
//                              [--kbits n] [--wait ms] [--break at,seconds]
//              bun run measure --receive-only [--height 1080] [--seconds 60] [--port n] [--allow] [--screen]
//   Windows    build\deskcam_meter.exe, with the words in tests/meter.cpp
// Without --there, start the command on the other computer by hand when this one says so.
// --sleep only tells the app what the system would tell it; no computer sleeps. --kbits, --wait and --break send through
// a detour on the Mac that is slow, late, or broken for a while.
import { join, resolve } from "node:path";

export type Frame = { arrived: number; shown: number; black: boolean }; // Both in ms; shown on the sender's clock, 0: unreadable.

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

/** `ahead`: how far the clock of the computer that sends is ahead of the other one's, in ms. */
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
    seconds: time,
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

/** The answer that took the least time says most: the other computer read its clock somewhere in the middle of it. */
export function ahead(answers: { asked: number; there: number; got: number }[]): { ms: number; within: number } {
  const best = answers.reduce((a, b) => (b.got - b.asked < a.got - a.asked ? b : a));
  return { ms: best.there - (best.asked + best.got) / 2, within: (best.got - best.asked) / 2 };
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

const kPython = "python3 -uc 'import sys,time\nfor l in sys.stdin: print(time.time()*1000)'";

/** How far the clock that `command` reads, one time for every line it gets, is ahead of this computer's. */
export async function compareClocks(command: string[], now: () => number): Promise<{ ms: number; within: number }> {
  const p = Bun.spawn(command, { stdin: "pipe", stdout: "pipe", stderr: "ignore" });
  const lines = p.stdout.pipeThrough(new TextDecoderStream()).getReader();
  const answers = [];
  for (let i = 0; i < 100; ++i) {
    const asked = now();
    p.stdin.write("\n");
    await p.stdin.flush();
    const { value, done } = await lines.read();
    if (done) break;
    answers.push({ asked, there: Number(value), got: now() });
  }
  p.stdin.end();
  if (!answers.length) throw new Error(`no answer from ${command.join(" ")}`);
  return ahead(answers);
}

async function onThePC(words: string[]) {
  const take = (name: string) => (words.includes(name) ? words.splice(words.indexOf(name), 2)[1] : undefined);
  const ssh = take("--ssh"), to = take("--to"), there = take("--there"), raw = take("--raw"), clock = take("--clock") ?? kPython;
  if (!ssh) throw new Error("say --ssh <name of the other computer>: the two clocks are compared over ssh");
  if (to && !there) throw new Error("say --there <command that receives on the other computer>");
  const meter = join(resolve(import.meta.dir, ".."), "build", "deskcam_meter.exe");
  const far = there && ["ssh", ssh, there];
  const [receive, send] = to ? [far as string[], [meter, "--send", to, ...words]] : [[meter, ...words], far];

  const now = await pcClock();
  const before = await compareClocks(["ssh", ssh, clock], now);
  const receiver = Bun.spawn(receive, { stdout: "pipe", stderr: "inherit" });
  let text = "", sender: Bun.Subprocess | undefined;
  for await (const part of receiver.stdout.pipeThrough(new TextDecoderStream())) {
    text += part;
    if (sender || !/^ready /m.test(text)) continue;
    if (send) {
      sender = Bun.spawn(send, { stdout: "inherit", stderr: "inherit" });
      void sender.exited.then((code) => code && receiver.kill()); // Nothing will come.
    }
    else if (text === part) console.log("The camera is open. Start sending on the other computer now.");
  }
  const failed = await receiver.exited;
  if (raw) await Bun.write(raw, text);
  if (failed) {
    console.error(text.slice(0, 1000));
    sender?.kill();
    process.exit(1);
  }
  await sender?.exited;
  const after = await compareClocks(["ssh", ssh, clock], now);
  report(text, before, after, to ? -1 : 1);
}

/** `sign`: 1 when the clock that was compared is that of the computer that sends, -1 when it is the other one's. */
export function report(text: string, before: { ms: number; within: number }, after: { ms: number; within: number }, sign: number) {
  const { frames, cpu } = read(text);
  const start = frames[0]?.arrived ?? 0;
  const s = sum(frames, (sign * (before.ms + after.ms)) / 2);
  const ms = (v: number) => `${v.toFixed(0)} ms`;
  const spans = (list: { from: number; ms: number }[]) =>
    list.length ? list.map((g) => `${ms(g.ms)} at ${((g.from - start) / 1000).toFixed(1)} s`).join(", ") : "none";
  console.log(`clocks: the other one is ${before.ms.toFixed(1)} ms ahead (after: ${after.ms.toFixed(1)}), known to ${Math.max(before.within, after.within).toFixed(1)} ms`);
  console.log(`new pictures: ${s.pictures}, ${s.perSecond.toFixed(1)} a second for ${s.seconds.toFixed(0)} s; first at ${((s.first - start) / 1000).toFixed(1)} s; clock not readable in ${s.unreadable}`);
  console.log(`delay, from the window to the picture that came: median ${ms(s.delay.median)}, 95 % under ${ms(s.delay.p95)}, worst ${ms(s.delay.worst)}`);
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
    const what = words[0] === "--receive-only" ? ["--measure-receive", ...words.slice(1)] : ["--measure", ...words];
    const p = Bun.spawn([join(bin, "e2e"), ...what], { stdout: "inherit", stderr: "inherit" });
    process.exit(await p.exited);
  }
  await onThePC(words);
}
