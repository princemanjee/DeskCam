// Builds DeskCam for Linux, which is build/deskcam, and its tests.
//   bun run build   build only, in build/
//   bun run check   build, then the tests; they need no screen and no camera
//   bun run slow    build, then only the test of the sender on a way that gets slow. It needs root with the right to
//                   shape the network, and iproute2; without them `bun run check` says that it was not run.
// Needs CMake, Ninja, libyuv, OpenH264, PipeWire, Qt 6 and a C++20 compiler, and for the tests also WirePlumber, D-Bus,
// libjpeg, cpio, dpkg-dev and desktop-file-utils: linux/Dockerfile has the names of the packages. On a Mac, `bun run linux:check` runs the check in a container, and
// `bun run linux:e2e` tests the app with its real camera on a real desktop in a virtual machine.
import { rmSync } from "node:fs";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dir, "..");
const out = join(root, "build");

function run(...cmd: string[]) {
  const p = Bun.spawnSync(cmd, { cwd: root, stdout: "inherit", stderr: "inherit" });
  if (p.exitCode !== 0) {
    console.error(`failed (${p.exitCode ?? p.signalCode}): ${cmd.join(" ")}`);
    process.exit(p.exitCode || 1);
  }
}

const unknown = process.argv.slice(2).filter((arg) => arg !== "--test" && arg !== "--slow");
if (unknown.length) {
  console.error(`Not there on Linux yet: ${unknown.join(" ")}`);
  process.exit(1);
}

run("cmake", "-S", join(root, "linux"), "-B", out, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo");
run("cmake", "--build", out);

/** The sender on a way that gets slow. The test makes a part of this computer's network slow, which only root may. */
function slowWay() {
  console.log("slow_way_tests");
  const test = join(out, "slow_way_tests");
  if (Bun.spawnSync([test, "--possible"]).exitCode === 0) return run(test);
  const why = "NOT RUN: slow_way_tests needs root with the right to shape the network (NET_ADMIN), and the tc command.";
  console.log(`${why} On a Mac, bun run linux:check has both, and bun run slow runs this test alone.`);
  if (process.argv.includes("--slow")) process.exit(1);
}
if (process.argv.includes("--slow")) slowWay();

if (process.argv.includes("--test")) {
  for (const name of ["core_tests", "protocol_tests", "composer_tests", "device_tests", "shadow_tests", "camera_picture_tests", "engine_tests"]) {
    console.log(name);
    run(join(out, name));
  }
  console.log("package");
  for (const old of new Bun.Glob("deskcam_*.deb").scanSync(out)) rmSync(join(out, old)); // Of another version.
  run("cmake", "--build", out, "--target", "package");
  run(join(root, "linux/tests/package.sh"), out, join(root, "package.json"));
  // With a message bus, a PipeWire and settings of their own, never those of the desktop.
  for (const name of ["receiver_tests", "sender_tests", "pw_stream_tests", "portal_tests", "camera_source_tests", "app_tests"]) {
    console.log(name);
    run(join(root, "linux/tests/session.sh"), join(out, name));
  }
  slowWay();
  // On an X server of their own that shows nothing, with the window manager of Xfce: with its compositor and without,
  // side by side, because they mostly wait.
  const runs = ["x11_tests", "x11_app_tests"].flatMap((name) => ["on", "off"].map((compositor) => {
    const cmd = [join(root, "linux/tests/session.sh"), join(root, "linux/tests/x11.sh"), compositor, join(out, name)];
    const p = Bun.spawn(cmd, { cwd: root, stdout: "pipe", stderr: "pipe" });
    return { name, compositor, said: Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text(), p.exited]) };
  }));
  let failed = false;
  for (const { name, compositor, said } of runs) {
    const [text, errors, code] = await said;
    console.log(`${name}, compositor ${compositor}\n${text}`);
    if (code === 0) continue;
    console.error(`${errors}\nfailed (${code}): ${name}`);
    failed = true;
  }
  if (failed) process.exit(1);
}
