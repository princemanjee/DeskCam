// `bun run linux:e2e`, on the Mac: tests the Linux camera device, and DeskCam itself on a GNOME and a Plasma that nobody
// sees, with browsers and a call app that use its camera, in a virtual machine with Ubuntu's own kernel, because a
// container has no camera devices. `bun run linux:desktop` is for what a container does have. It makes the
// machine (linux/vm.yaml), copies this folder into it, builds and tests there, and deletes the machine, also after a
// failure or Ctrl+C. No window opens on the Mac, and nothing in this folder changes. Only Lima's download of Ubuntu
// stays, which makes the next run quicker.
import { resolve } from "node:path";

if (process.platform !== "darwin") {
  console.error("linux:e2e is for the Mac: it makes a virtual machine with Lima.");
  process.exit(1);
}
if (!Bun.which("limactl")) {
  console.error("Lima is needed: brew install lima");
  process.exit(1);
}

const root = resolve(import.meta.dir, "..");
const machine = `deskcam-linux-e2e-${process.pid}`;
const started = performance.now();

let running: Bun.Subprocess | undefined;
let stopped = false;
for (const signal of ["SIGINT", "SIGTERM"] as const)
  process.on(signal, () => {
    stopped = true;
    running?.kill("SIGINT");
  });

function step(text: string) {
  console.log(`\n[${((performance.now() - started) / 1000).toFixed(0)} s] ${text}`);
}

async function run(cmd: string[], stdin: "ignore" | ReadableStream = "ignore") {
  if (stopped) throw new Error("stopped");
  const p = Bun.spawn(cmd, { cwd: root, stdin, stdout: "inherit", stderr: "inherit" });
  running = p;
  if (await p.exited) throw new Error(`failed (${p.exitCode ?? p.signalCode}): ${cmd.join(" ")}`);
}

const inside = (command: string) => ["limactl", "shell", "--workdir", "/", machine, "bash", "-c", `cd && ${command}`];

/** What the program that looks for the camera says when the module is loaded with these options, or not at all. */
async function expectFound(options: string | undefined, want: string) {
  if (stopped) throw new Error("stopped");
  const load = options === undefined ? "true" : `sudo modprobe v4l2loopback ${options} && sudo udevadm settle`;
  const p = Bun.spawn(inside(`sudo modprobe -r v4l2loopback && ${load} && (sg video -c 'build/camera_tool find' || true)`), {
    stdin: "ignore", stdout: "pipe", stderr: "inherit",
  });
  running = p;
  const got = (await new Response(p.stdout).text()).trim();
  if ((await p.exited) || got !== want) throw new Error(`module options ${options ?? "(not loaded)"}: got "${got}", want "${want}"`);
  console.log(`ok    ${options === undefined ? "module not loaded" : options || "the options of the package"}: ${got}`);
}

let code = 0;
try {
  step("Making the virtual machine, with the camera module");
  await run(["limactl", "--log-level=warn", "start", "--tty=false", `--name=${machine}`, "linux/vm.yaml"]);

  step("Building in it");
  const files = Bun.spawn(["tar", "--no-xattrs", "-cf", "-", "linux", "src/core", "src/app/deskcam.ico", "src/app/sending.ico", "tests", "docs/about.md", "package.json"], {
    cwd: root, stdout: "pipe", stderr: "inherit", env: { ...process.env, COPYFILE_DISABLE: "1" },
  });
  await run(inside("mkdir source && tar -xf - -C source"), files.stdout);
  if (await files.exited) throw new Error("the folder could not be copied");
  await run(inside("cmake -S source/linux -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo > /dev/null && "
    + "cmake --build build --target loopback_tests camera_tool gnome_tests desktop_tests webcam_tests deskcam"));

  step("Finding the camera");
  await expectFound(undefined, "The DeskCam camera is not installed. Run "
    + "sudo apt install linux-main-modules-v4l2loopback-$(uname -r), then restart.");
  await expectFound("card_label=Other",
    "Another program uses the camera module of this computer, so there is no DeskCam camera.");
  await expectFound("devices=2 video_nr=50,51 exclusive_caps=1,1 card_label=Other,DeskCam", "/dev/video51");
  await expectFound("", "/dev/video60");

  step("Testing the camera");
  await run(inside("sg video -c build/loopback_tests"));

  step("Testing a window on GNOME");
  // On a desktop, the logged-in user has the camera. The group will not do here: the portal looks into who asks, and
  // may not when that program runs with another group than itself.
  await run(inside("sudo chown \"$USER\" /dev/video60 && "
    + "source/linux/tests/gnome/session.sh build/gnome_tests source/linux/tests/gnome"));

  const desktop = (way: string, tray = "", program = "build/deskcam") =>
    run(inside(`source/linux/tests/gnome/session.sh ${tray} build/desktop_tests source/linux/tests/gnome ${program} ${way}`));
  step("Using DeskCam by the tray");
  await desktop("tray", "--tray");
  step("Using DeskCam on a desktop without a tray");
  await desktop("alone");
  step("Using an installed camera");
  // One of the kernel's own test driver, with the formats of a webcam. Like every camera of a desktop, it belongs to the
  // user who is logged in, also when it is plugged in again.
  await run(inside("mkdir -p ~/.config/systemd/user/pipewire.service.d && "
    + "printf '%s\\n' '[Service]' \"Environment=LD_PRELOAD=$HOME/build/libusual_controls.so\" "
    + "> ~/.config/systemd/user/pipewire.service.d/deskcam-test.conf && systemctl --user daemon-reload && "
    + "systemctl --user restart pipewire.service wireplumber.service"));
  await run(inside("echo \"SUBSYSTEM==\\\"video4linux\\\", ATTR{name}==\\\"vivid*\\\", OWNER=\\\"$USER\\\"\" | "
    + "sudo tee /etc/udev/rules.d/90-deskcam-test.rules > /dev/null && sudo udevadm control --reload && "
    + "sudo modprobe vivid n_devs=1 node_types=0x1 num_inputs=1 input_types=0 && sudo udevadm settle && build/webcam_tests"));
  await desktop("webcam", "--tray");
  step("Using DeskCam on X11, by its own list");
  await run(inside("source/linux/tests/x11.sh on build/desktop_tests source/linux/tests/gnome build/deskcam x11"));
  step("DeskCam beside its test copy, and without the camera module");
  await run(inside("sudo modprobe -r v4l2loopback && sudo modprobe v4l2loopback devices=2 video_nr=50,51 exclusive_caps=1,1 "
    + "card_label='DeskCam,DeskCam test copy' && sudo udevadm settle && sudo chown \"$USER\" /dev/video50 /dev/video51"));
  await desktop("copies");
  step("Receiving from another machine, which the test sender is");
  // The system goes through all of its steps for sleeping, and in place of the last one waits for 3 seconds.
  await run(inside("sudo mkdir -p /run/systemd/system/systemd-suspend.service.d && "
    + "printf '[Service]\\nExecStart=\\nExecStart=/usr/bin/sleep 3\\n' | sudo tee /run/systemd/system/systemd-suspend.service.d/pretend.conf > /dev/null && "
    + "sudo systemctl daemon-reload"));
  await desktop("receive", "--tray");
  step("Sending from one test copy to another");
  await run(inside("sudo modprobe -r v4l2loopback && sudo modprobe v4l2loopback devices=2 video_nr=50,51 exclusive_caps=1,1 "
    + "card_label='DeskCam test copy,DeskCam second test copy' && sudo udevadm settle && sudo chown \"$USER\" /dev/video50 /dev/video51"));
  await desktop("send", "--tray");
  await run(inside("sudo modprobe -r v4l2loopback"));
  await desktop("missing");
  step("Installing the package, using it and removing it");
  // First everything goes that stood in for it. On ARM the package asks for the module that is compiled here.
  await run(inside("rm -rf ~/.config/DeskCam ~/.local/share/applications/io.github.princemanjee.deskcam.desktop && "
    + "sudo rm /etc/modprobe.d/deskcam.conf && sudo DEBIAN_FRONTEND=noninteractive apt-get purge -y v4l2loopback-dkms > /dev/null 2>&1 && "
    + "cmake --build build --target deskcam icon_files > /dev/null && (cd build && cpack > /dev/null)"));
  await run(inside("source/linux/tests/installed.sh install ~/build/deskcam_*.deb && sudo udevadm settle && sudo chown \"$USER\" /dev/video60 && "
    + "source/linux/tests/installed.sh use"));
  await desktop("installed", "--tray", "/usr/bin/deskcam");
  step("Calling with the camera, in two browsers and a call app");
  // The browsers as Ubuntu installs them, which is with a sandbox that has to let the camera in.
  await run(inside("(sudo snap install firefox && sudo snap install chromium) > snaps.log 2>&1 & "
    + "cd && sudo DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends baresip-core baresip-ffmpeg imagemagick "
    + "kwin-wayland plasma-workspace plasma-desktop xdg-desktop-portal-kde > plasma.log 2>&1 || { tail -n 20 plasma.log; exit 1; }; "
    + "wait $! || { tail -n 5 snaps.log; exit 1; }"));
  await desktop("calls", "--tray", "/usr/bin/deskcam");
  step("Using DeskCam on Plasma");
  const plasma = (scale: number, program: string) => run(inside(`source/linux/tests/plasma/session.sh ${scale} ${program}`));
  await plasma(1, "build/gnome_tests source/linux/tests/gnome");
  await plasma(1, "build/desktop_tests source/linux/tests/gnome /usr/bin/deskcam plasma");
  step("Using DeskCam on Plasma with a scale of 125 %");
  await plasma(1.25, "build/desktop_tests source/linux/tests/gnome /usr/bin/deskcam plasma plasma_");
  await run(inside("source/linux/tests/installed.sh remove"));
} catch (error) {
  console.error(stopped ? "Stopped." : `${error instanceof Error ? error.message : error}`);
  code = 1;
} finally {
  step("Deleting the virtual machine");
  const removed = Bun.spawnSync(["limactl", "--log-level=warn", "delete", "--force", machine], { stdout: "inherit", stderr: "inherit" });
  const left = Bun.spawnSync(["limactl", "list", "--quiet"]).stdout.toString().split("\n").includes(machine);
  if (removed.exitCode !== 0 || left) {
    console.error(`It is still there. Delete it with: limactl delete --force ${machine}`);
    code = 1;
  }
}
step(code ? "Failed" : "Passed");
process.exit(code);
