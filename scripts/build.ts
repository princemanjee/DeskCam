// Builds DeskCam. On a Mac this is scripts/build-mac.ts, on Linux scripts/build-linux.ts;
// on Windows, with the Visual Studio C++ tools:
//   bun run build   build only
//   bun run check   build, then the tests that need no setup and show nothing on screen; the last of them alone,
//                   for a minute: the sender on a way that gets slow
//   bun run slow    build, then only the test of the sender on a way that gets slow, with its table
//   bun run e2e     build, capture test windows, then drive a test copy of the app and its camera
//                   (needs DeskCam.exe --install once; a running DeskCam is left alone)
//   bun run try:receive   build, then start a test copy that can receive from your real machines
import { existsSync } from "node:fs";
import { join, resolve } from "node:path";

if (process.platform === "darwin") {
  await import("./build-mac.ts");
  process.exit(0);
}
if (process.platform === "linux") {
  await import("./build-linux.ts");
  process.exit(0);
}

const root = resolve(import.meta.dir, "..");
const out = join(root, "build");

function run(cmd: string[], env = process.env) {
  const p = Bun.spawnSync(cmd, { cwd: root, env, stdout: "inherit", stderr: "inherit" });
  if (p.exitCode !== 0) {
    console.error(`failed (${p.exitCode}): ${cmd.join(" ")}`);
    process.exit(p.exitCode || 1);
  }
}

function findVisualStudio(): string {
  const vswhere = join(
    process.env["ProgramFiles(x86)"] ?? "C:/Program Files (x86)",
    "Microsoft Visual Studio/Installer/vswhere.exe",
  );
  if (existsSync(vswhere)) {
    const p = Bun.spawnSync([
      vswhere, "-latest", "-products", "*", "-version", "[17.0,",
      "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
      "-property", "installationPath",
    ]);
    const path = p.stdout.toString().trim().split(/\r?\n/)[0];
    if (path) return path;
  }
  console.error("Visual Studio 2022 (or its Build Tools) with the C++ x64 tools is needed.");
  process.exit(1);
}

const vs = findVisualStudio();

// Take the environment that vcvars64.bat sets up, so cmake finds cl and the SDK.
const probe = Bun.spawnSync(["cmd.exe", "/d", "/c", "call", join(vs, "VC/Auxiliary/Build/vcvars64.bat"), ">nul", "&&", "set"]);
const env: Record<string, string> = {};
for (const line of probe.stdout.toString().split(/\r?\n/)) {
  const at = line.indexOf("=");
  if (at > 0) env[line.slice(0, at)] = line.slice(at + 1);
}
if (!env.INCLUDE) {
  console.error("vcvars64.bat did not set up the C++ tools:\n" + probe.stderr.toString());
  process.exit(1);
}

const cmakeDir = join(vs, "Common7/IDE/CommonExtensions/Microsoft/CMake");
const cmake = join(cmakeDir, "CMake/bin/cmake.exe");
const ninja = join(cmakeDir, "Ninja/ninja.exe");

run([cmake, "-S", root, "-B", out, "-G", "Ninja", `-DCMAKE_MAKE_PROGRAM=${ninja}`, "-DCMAKE_BUILD_TYPE=RelWithDebInfo"], env);
run([cmake, "--build", out], env);

if (process.argv.includes("--test")) {
  // Side by side: they share nothing and mostly wait. What each says is shown in one piece.
  const thirds = (name: string) => [1, 2, 3].map((n) => [name, `${n}/3`]);
  const all = [["core_tests"], ["protocol_tests"], ["camera_tests"], ["source_tests"], ...thirds("receiver_tests"), ...thirds("sender_tests")];
  const tests = all.map(([name, ...part]) => {
    const p = Bun.spawn([join(out, `${name}.exe`), ...part], { cwd: root, stdout: "pipe", stderr: "inherit" });
    return { name: [name, ...part].join(" "), exit: p.exited, text: new Response(p.stdout).text() };
  });
  let failed = 0;
  for (const { name, exit, text } of tests) {
    console.log(`${name}\n${await text}`);
    if (await exit) {
      console.error(`failed (${await exit}): ${name}`);
      failed = 1;
    }
  }
  if (failed) process.exit(1);
}
// The sender on a way that gets slow. After the other tests and never beside them: it measures time.
if (process.argv.includes("--test") || process.argv.includes("--slow")) {
  process.env.DESKCAM_SLOW_WAY = "1"; // Without it the test says that it was not run.
  run([join(out, "sender_tests.exe"), "on_a_way_that_gets_slow"]);
}
if (process.argv.includes("--e2e")) {
  run([join(out, "capture_tests.exe")]);
  run([join(out, "e2e_tests.exe"), ...process.argv.slice(3)]);
}
if (process.argv.includes("--try-receive")) {
  const p = Bun.spawn([join(out, "DeskCam.exe"), "--test-copy", "--tailscale"], { cwd: out });
  console.log("A test copy of DeskCam has started. Turn on Receive from my machines in its tray menu,");
  console.log("then choose this PC under Send to on the Mac. Its camera is called DeskCam test copy.");
  console.log("This ends when you quit the test copy, and the test copy ends with this.");
  process.exit(await p.exited);
}
