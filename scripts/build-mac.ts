// Builds DeskCam for the Mac with the command line tools; no Xcode needed.
//   bun run build   build/DeskCam.app
//   bun run check   build, and beside it the tests that need no permission and show nothing on screen
//   bun run slow    only the test of the sender on a way that gets slow, with its table
//   bun run e2e     build, then capture, send and receive small test windows with the real app, and use it together with macOS:
//                   its picker, Stop Sharing, full screen (about a minute; the terminal needs Screen Recording and
//                   Accessibility)
//   bun run try:send   build, then the app with a test receiver beside it, to try "Send to" by hand
//   bun run try:receive   build, then a test copy with its own settings that receives from your real machines
import { copyFileSync, cpSync, mkdirSync, rmSync } from "node:fs";
import { join, resolve } from "node:path";
import { version } from "../package.json";

const root = resolve(import.meta.dir, "..");
const mac = join(root, "mac");
const app = join(root, "build", "DeskCam.app");

/** Runs a command and returns what it wrote. A failure shows all of it and ends the build. */
async function run(...cmd: string[]): Promise<string> {
  const p = Bun.spawn(cmd, { cwd: root, stdout: "pipe", stderr: "pipe" });
  const [out, err, code] = await Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text(), p.exited]);
  if (code !== 0) {
    console.error(`${out}${err}\nfailed (${code}): ${cmd.join(" ")}`);
    process.exit(code);
  }
  return out;
}

async function build(): Promise<string> {
  const release = ["swift", "build", "--package-path", mac, "-c", "release"];
  await run(...release);
  const bin = (await run(...release, "--show-bin-path")).trim();

  rmSync(app, { recursive: true, force: true });
  mkdirSync(join(app, "Contents/MacOS"), { recursive: true });
  mkdirSync(join(app, "Contents/Resources"), { recursive: true });
  copyFileSync(join(bin, "DeskCam"), join(app, "Contents/MacOS/DeskCam"));
  await run("strip", "-S", join(app, "Contents/MacOS/DeskCam")); // Or it names the folder it was built in.
  const plist = join(app, "Contents/Info.plist");
  copyFileSync(join(mac, "Info.plist"), plist);
  await run("plutil", "-replace", "CFBundleShortVersionString", "-string", version, plist);
  copyFileSync(join(root, "LICENSE"), join(app, "Contents/Resources/LICENSE.txt"));
  await run("sips", "-s", "format", "icns", join(root, "src/app/deskcam.ico"), "--out", join(app, "Contents/Resources/DeskCam.icns"));
  await run("codesign", "--force", "--sign", "-", app);
  await run("codesign", "--verify", "--strict", app);
  console.log(`built ${app}`);
  return bin;
}

async function test() {
  // Without Xcode, SwiftPM does not always find the macros of Swift Testing by itself.
  const plugins = join((await run("xcode-select", "-p")).trim(), "usr/lib/swift/host/plugins/testing");
  // Its own build folder, because SwiftPM locks the one the release build uses.
  const out = await run("swift", "test", "--package-path", mac, "--scratch-path", join(mac, ".build/tests"), "-Xswiftc", "-plugin-path", "-Xswiftc", plugins);
  console.log(out.split("\n").filter((line) => /^. (Test|Suite) /.test(line) && !line.endsWith("started.")).join("\n"));
}

/** The sender on a way that gets slow. After the other tests and never beside them: it measures time. */
async function slowWay() {
  const plugins = join((await run("xcode-select", "-p")).trim(), "usr/lib/swift/host/plugins/testing");
  const p = Bun.spawn(
    ["swift", "test", "--package-path", mac, "--scratch-path", join(mac, ".build/tests"), "-Xswiftc", "-plugin-path", "-Xswiftc", plugins, "--filter", "SlowWayTests"],
    { cwd: root, env: { ...process.env, DESKCAM_SLOW_WAY: "1" }, stdout: "pipe", stderr: "pipe" },
  );
  const [out, err, code] = await Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text(), p.exited]);
  // Its table, and what the tests say.
  console.log(out.split("\n").filter((line) => /^ {6}|^. (Test|Suite) |^↳ {2}/.test(line) && !line.endsWith("started.")).join("\n"));
  if (code !== 0) {
    console.error(`${out}${err}\nfailed (${code}): the sender on a way that gets slow`);
    process.exit(code);
  }
}

if (process.argv.includes("--slow")) {
  await slowWay();
  process.exit(0);
}

const [bin] = await Promise.all([build(), process.argv.includes("--test") ? test() : undefined]);
if (process.argv.includes("--test")) await slowWay();

/** The built app under another name, so that opening and quitting it leaves a DeskCam in use alone. */
async function testCopy(): Promise<string> {
  const copy = join(root, "build", "DeskCam e2e.app");
  rmSync(copy, { recursive: true, force: true });
  cpSync(app, copy, { recursive: true });
  const plist = join(copy, "Contents/Info.plist");
  await run("plutil", "-replace", "CFBundleIdentifier", "-string", "io.github.princemanjee.deskcam.e2e", plist);
  await run("codesign", "--force", "--sign", "-", copy);
  return copy;
}

if (process.argv.includes("--e2e")) {
  // One after the other: when two of them capture at once, macOS interrupts both.
  let worst = 0;
  const copy = await testCopy();
  for (const args of [[], ["--camera"], ["--send"], ["--receive"], ["--system", copy]]) {
    const p = Bun.spawn([join(bin, "e2e"), ...args], { stdout: "inherit", stderr: "inherit" });
    worst = Math.max(worst, await p.exited);
  }
  rmSync(copy, { recursive: true, force: true });
  process.exit(worst);
}
if (process.argv.includes("--try")) {
  const p = Bun.spawn([join(bin, "e2e"), "--by-hand"], { stdout: "inherit", stderr: "inherit" });
  process.exit(await p.exited);
}
if (process.argv.includes("--try-receive")) {
  const p = Bun.spawn([join(bin, "e2e"), "--receive-by-hand"], { stdout: "inherit", stderr: "inherit" });
  process.exit(await p.exited);
}
