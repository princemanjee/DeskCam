// Builds what there is of DeskCam for Linux: the shared code, the picture, the camera device, the windows and
// monitors of a Wayland desktop, and their tests. There is no app yet.
//   bun run build   build only, in build/
//   bun run check   build, then the tests; they need no screen and no camera
// Needs CMake, Ninja, libyuv, PipeWire, Qt 6 and a C++20 compiler, and for the tests also WirePlumber and D-Bus:
// linux/Dockerfile has the names of the packages. On a Mac, `bun run linux:check` runs the check in a container, and
// `bun run linux:e2e` tests the camera device and a real desktop in a virtual machine.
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

const unknown = process.argv.slice(2).filter((arg) => arg !== "--test");
if (unknown.length) {
  console.error(`Not there on Linux yet: ${unknown.join(" ")}`);
  process.exit(1);
}

run("cmake", "-S", join(root, "linux"), "-B", out, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo");
run("cmake", "--build", out);

if (process.argv.includes("--test")) {
  for (const name of ["core_tests", "protocol_tests", "composer_tests", "device_tests", "shadow_tests"]) {
    console.log(name);
    run(join(out, name));
  }
  // With a message bus and a PipeWire of their own, never those of the desktop.
  for (const name of ["pw_stream_tests", "portal_tests"]) {
    console.log(name);
    run(join(root, "linux/tests/session.sh"), join(out, name));
  }
}
