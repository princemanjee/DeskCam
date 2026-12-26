// `bun run linux:desktop`, on the Mac: installs the package on Ubuntu with an Xfce desktop and uses DeskCam there with
// the mouse, in a throwaway container of the image fleetcommand/linux-ubuntu. Nobody sees that desktop.
//   --x64             the same for x86-64, on fleetcommand/linux-ubuntu-x64. The Mac plays that processor, so it is slow,
//                     and its speeds say nothing.
//   --measure         in place of the tests: sends a busy window from Linux to the Mac and from the Mac to Linux, for a
//                     minute in each size, and reports as `bun run measure`. Test windows open on the Mac, which needs
//                     Screen Recording for the terminal, and `bun run build` before.
//   --windows <name for ssh> --folder <with deskcam_meter.exe> --address <its Tailscale address> [--no-camera]
//                     with --measure: a Windows PC in place of the Mac. A scheduled task starts the meter on its
//                     desktop. The container is reached by port 47655 of this Mac's Tailscale address, so the PC takes
//                     it for the Mac, and so does its question.
//   --as-camera       with --measure: the Mac sends the same picture from a made-up camera and not from a window, which
//                     needs no Screen Recording, so it also works over ssh
//   --deb <file>      installs this package, such as the one of a release, and not the one that is made here
//   --seconds n       in place of 60
//   --pictures <folder>   pictures of both ends, to look at
//   --keep            leaves the container, to look at what went wrong
// A container has no camera devices and is in no Tailscale network: linux/tests/xfce/tailscale stands in for that one.
// The containers and what was built are removed at the end, also after a failure or Ctrl+C.
import { cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { compareClocks, report } from "./measure.ts";

if (process.platform !== "darwin") {
  console.error("linux:desktop is for the Mac: it needs Docker and the images of the Linux desktops.");
  process.exit(1);
}
const words = process.argv.slice(2);
const has = (name: string) => words.includes(name);
const value = (name: string) => (has(name) ? words[words.indexOf(name) + 1] : undefined);
const x64 = has("--x64"), seconds = Number(value("--seconds") ?? 60), pictures = value("--pictures");
const windows = value("--windows"), folder = value("--folder"), address = value("--address"), deb = value("--deb");
if (windows && !(folder && address)) {
  console.error("--windows needs --folder and --address too");
  process.exit(1);
}

const root = resolve(import.meta.dir, "..");
// The real port belongs to the DeskCam that a person is using. The first leads into the container, and is the one of a
// Windows PC; at the second one the Mac receives.
const kPort = 47655, kMacPort = 47656;
const image = `fleetcommand/linux-ubuntu${x64 ? "-x64" : ""}`;
const platform = ["--platform", x64 ? "linux/amd64" : "linux/arm64"];
const name = `deskcam-linux-desktop-${process.pid}`;
const started = performance.now();
let stopped = false;
let running: Bun.Subprocess | undefined;
for (const signal of ["SIGINT", "SIGTERM"] as const)
  process.on(signal, () => {
    stopped = true;
    running?.kill();
  });

function step(text: string) {
  console.log(`\n[${((performance.now() - started) / 1000).toFixed(0)} s] ${text}`);
}
async function run(...cmd: string[]) {
  if (stopped) throw new Error("stopped");
  running = Bun.spawn(cmd, { cwd: root, stdin: "ignore", stdout: "inherit", stderr: "inherit" });
  const code = await running.exited;
  if (code || stopped) throw new Error(`failed (${code}): ${cmd.join(" ")}`);
}
/** Runs a program and gives what it wrote. `onReady` begins once it has written the line `ready`. */
async function listen(cmd: string[], ready = /^$/, onReady: () => void = () => {}): Promise<string> {
  const p = Bun.spawn(cmd, { cwd: root, stdin: "ignore", stdout: "pipe", stderr: "inherit" });
  running = p;
  let text = "", began = false;
  for await (const part of p.stdout.pipeThrough(new TextDecoderStream())) {
    text += part;
    if (began || !ready.test(text)) continue;
    began = true;
    onReady();
  }
  if (await p.exited) throw new Error(`failed (${p.exitCode}): ${cmd.join(" ")}\n${text.slice(-1000)}`);
  return text;
}
// No graphics card in there, and nobody who reads what the desktop's libraries say about that.
const quiet = ["--env", "QT_LOGGING_RULES=*.warning=false", "--env", "GSK_RENDERER=cairo", "--env", "GDK_DISABLE=vulkan,gl", "--env", "PICTURES=/pictures"];
const inside = (...cmd: string[]) => ["docker", "exec", ...quiet, name, ...cmd];
const onDesktop = (...cmd: string[]) => inside("/tests/xfce/session.sh", ...cmd);

const work = mkdtempSync(join(tmpdir(), "deskcam-desktop-"));
const seen = pictures ? resolve(pictures) : join(work, "pictures");
mkdirSync(seen, { recursive: true });

/** The Mac's half: DeskCam as a test copy, with made-up answers from Tailscale, on 127.0.0.1. */
async function macHalf(): Promise<Half> {
  const bin = (await listen(["swift", "build", "--package-path", "mac", "-c", "release", "--show-bin-path"])).trim();
  const e2e = (port: number, ...rest: string[]) => [join(bin, "e2e"), ...rest, "--here", "--port", `${port}`];
  return {
    name: "the Mac",
    at: ["host.docker.internal", `${kMacPort}`],
    clock: undefined,
    receive: (height) => e2e(kMacPort, "--measure-receive", "--height", `${height}`, "--allow", "--seconds", `${seconds + 20}`, ...(pictures ? ["--pictures", seen] : [])),
    send: (width) => e2e(kPort, "--measure", "--width", `${width}`, "--seconds", `${seconds + 5}`, ...(has("--as-camera") ? ["--as-camera"] : [])),
    after: () => {},
  };
}

/** The half on a Windows PC. ssh has no desktop, so a scheduled task starts the meter on the one of the user. */
function windowsHalf(ssh: string, there: string, host: string): Half {
  const task = "deskcam-linux-desktop";
  const own = Bun.spawnSync(["/Applications/Tailscale.app/Contents/MacOS/Tailscale", "status", "--json"], { env: { ...process.env, TAILSCALE_BE_CLI: "1" } });
  const self = JSON.parse(own.stdout.toString()).Self.DNSName.split(".")[0];
  // Its lines go to a file, which is shown here as it grows.
  const start = (...rest: string[]) => {
    const line = `${there}\\deskcam_meter.exe ${rest.join(" ")} --port ${kPort} ${has("--no-camera") ? "--no-camera" : ""}`;
    writeFileSync(join(work, "run.cmd"), `@echo off\r\n${line} > ${there}\\out.txt 2> ${there}\\err.txt\r\necho over >> ${there}\\out.txt\r\n`);
    writeFileSync(join(work, "watch.ps1"), [
      `Remove-Item '${there}\\out.txt' -ErrorAction SilentlyContinue`,
      `schtasks /create /f /it /sc once /st 23:59 /tn ${task} /tr '${there}\\run.cmd' | Out-Null`,
      `schtasks /run /tn ${task} | Out-Null`,
      `while (!(Test-Path '${there}\\out.txt')) { Start-Sleep -Milliseconds 100 }`,
      `Get-Content '${there}\\out.txt' -Wait | ForEach-Object { if ($_ -match '^over') { break } else { $_ } }`,
    ].join("\r\n"));
    for (const file of ["run.cmd", "watch.ps1"]) {
      const copied = Bun.spawnSync(["scp", "-q", "-o", "BatchMode=yes", join(work, file), `${ssh}:${there.replaceAll("\\", "/")}/${file}`]);
      if (copied.exitCode) throw new Error(`cannot copy ${file} to ${ssh}: ${copied.stderr}`);
    }
    return ["ssh", "-o", "BatchMode=yes", ssh, `powershell -NoProfile -ExecutionPolicy Bypass -File ${there}\\watch.ps1`];
  };
  return {
    name: `the Windows PC ${ssh}`,
    at: [host, `${kPort}`],
    clock: ["ssh", "-o", "BatchMode=yes", ssh, `${there}\\deskcam_meter.exe --clock`],
    receive: (height) => start("--height", `${height}`, "--allow", "--seconds", `${seconds + 20}`, ...(pictures ? ["--pictures", there] : [])),
    send: (width) => start("--send", self, "--width", `${width}`, "--seconds", `${seconds + 5}`),
    after: () => {
      const said = Bun.spawnSync(["ssh", "-o", "BatchMode=yes", ssh, `schtasks /delete /f /tn ${task} & type ${there}\\err.txt`]);
      console.log(said.stdout.toString().trim());
    },
  };
}

interface Half {
  name: string;
  at: string[]; // Where the container finds it.
  clock: string[] | undefined; // Undefined: the clock is this Mac's.
  receive(height: number): string[];
  send(width: number): string[];
  after(): void;
}

/** How far the clock of Linux is ahead of the other half's. Both are compared with this Mac's. */
async function clocks(other: Half) {
  const now = () => performance.timeOrigin + performance.now();
  const wall = Date.now() - now(); // This Mac's clock may have been set since the program began.
  const linux = await compareClocks(["docker", "exec", "-i", name, "/made/deskcam_meter", "clock"], () => now() + wall);
  const there = other.clock ? await compareClocks(other.clock, () => now() + wall) : { ms: 0, within: 0 };
  return { ms: linux.ms - there.ms, within: linux.within + there.within + 1 };
}

async function measure(other: Half) {
  await run(...inside("/tests/xfce/connect.sh", ...other.at));
  let failed = 0;
  for (const height of [720, 1080]) {
    const width = (height * 16) / 9;
    for (const toLinux of [false, true]) {
      if (stopped) throw new Error("stopped");
      step(toLinux ? `From ${other.name} to Linux, ${width}x${height}` : `From Linux to ${other.name}, ${width}x${height}`);
      try {
        const before = await clocks(other);
        let sending: Promise<string> | undefined;
        const receive = toLinux ? onDesktop("/tests/xfce/pair.sh", "receive", `${height}`, `${seconds}`) : other.receive(height);
        const send = () => (toLinux ? other.send(width) : onDesktop("/tests/xfce/pair.sh", "send", `${width}`, `${seconds}`));
        const text = await listen(receive, toLinux ? /^listening$/m : /^ready /m, () => {
          sending = listen(send());
          sending.catch(() => {}); // Said below.
        });
        await sending;
        const after = await clocks(other);
        report(text, before, after, toLinux ? -1 : 1);
      } catch (error) {
        console.error(`${error instanceof Error ? error.message : error}`);
        failed++;
      } finally {
        other.after();
      }
    }
  }
  if (failed) throw new Error(`${failed} of 4 runs failed`);
}

let code = 0;
try {
  step(`Building the package and the tests for ${x64 ? "x86-64" : "ARM"}`);
  await run("docker", "build", "--quiet", ...platform, "--file", "linux/Dockerfile", "--tag", name, ".");
  // Six compilers at a time, or they take all the memory that the containers of this Mac share.
  await run("docker", "run", "--rm", "--init", ...platform, "--env", "CMAKE_BUILD_PARALLEL_LEVEL=6", "--name", name, "--volume", `${work}:/made`, name, "sh", "-ec",
    "cmake -S linux -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo > /dev/null; "
      + "cmake --build build --target deskcam icon_files xfce_tests deskcam_meter > /log || { tail -n 40 /log; exit 1; }; "
      + "(cd build && cpack > /dev/null); cp build/deskcam_*.deb build/xfce_tests build/deskcam_meter /made/");
  if (deb) {
    for (const made of new Bun.Glob("deskcam_*.deb").scanSync(work)) rmSync(join(work, made));
    cpSync(resolve(deb), join(work, "deskcam_given.deb"));
  }
  cpSync(join(root, "linux/tests"), join(work, "tests"), { recursive: true });

  step(`Installing ${deb ?? "it"} on ${image}`);
  const published = !has("--measure") ? [] : ["--publish", `${windows ? ownAddress() : "127.0.0.1"}:${kPort}:47653`];
  // Its own start-up would also start what the image is made for. NET_ADMIN is for its two made-up addresses.
  await run("docker", "run", "--detach", "--init", ...platform, "--name", name, "--hostname", "deskcam-linux", "--cap-add", "NET_ADMIN", ...published,
    "--volume", `${work}:/made:ro`, "--volume", `${join(work, "tests")}:/tests:ro`, "--volume", `${seen}:/pictures`, "--entrypoint", "sleep", image, "infinity");
  const apt = "DEBIAN_FRONTEND=noninteractive apt-get install -y";
  await run(...inside("sh", "-ec", `apt-get update -qq; ${apt} /made/deskcam_*.deb > /log 2>&1 || { tail -n 30 /log; exit 1; }; `
    + `grep '^DeskCam: ' /log || true; dpkg-query --show deskcam; `
    + `${apt} --no-install-recommends at-spi2-core dbus-bin gir1.2-atspi-2.0 gir1.2-gtk-4.0 gjs imagemagick iproute2 libglib2.0-bin socat xdotool xfce4-notifyd > /log 2>&1 || { tail -n 30 /log; exit 1; }; `
    + `chmod 777 /pictures`));

  if (has("--measure")) {
    await measure(windows ? windowsHalf(windows, folder!, address!) : await macHalf());
  } else {
    step("Using it on Xfce");
    if (!x64) await run(...onDesktop("/made/xfce_tests", "/tests/gnome"));
    else
      // What plays x86-64 on this Mac stops the X server after about a minute ("Failed to create temporary file"), in
      // whatever test that is. So each one gets a desktop of its own.
      for (const [, test] of readFileSync(join(root, "linux/tests/xfce_tests.cpp"), "utf8").matchAll(/^TEST\((\w+)\)/gm)) {
        await run(...inside("sh", "-c", "pkill -u fleet; sleep 1; rm -rf /tmp/run-fleet /tmp/.X0-lock /tmp/.X11-unix"));
        await run(...onDesktop("/made/xfce_tests", "/tests/gnome", test!));
      }
    step("Removing it");
    // Settings are there only once something was changed, and the last test changed nothing.
    await run(...inside("sh", "-ec", `settings=/home/fleet/.config/DeskCam/DeskCam.conf; [ -d "\${settings%/*}" ] || { echo "no $settings"; exit 1; }; echo '[General]' > "$settings"; `
      + `DEBIAN_FRONTEND=noninteractive apt-get remove -y deskcam > /log 2>&1 || { tail -n 30 /log; exit 1; }; `
      + `for gone in /usr/bin/deskcam /usr/share/applications/io.github.princemanjee.deskcam.desktop; do [ ! -e $gone ] || { echo "$gone is still there"; exit 1; }; done; `
      + `[ -e "$settings" ] || { echo "the settings are gone"; exit 1; }; echo 'ok    removed, and the settings stay'`));
  }
} catch (error) {
  console.error(stopped ? "Stopped." : `${error instanceof Error ? error.message : error}`);
  code = 1;
} finally {
  if (has("--keep")) console.log(`The container is still there. Remove it with: docker rm --force ${name}`);
  else Bun.spawnSync(["docker", "rm", "--force", name], { stdout: "ignore", stderr: "ignore" });
  Bun.spawnSync(["docker", "image", "rm", "--force", name], { stdout: "ignore", stderr: "ignore" });
  if (!has("--keep")) rmSync(work, { recursive: true, force: true });
}
step(code ? "Failed" : "Passed");
process.exit(code);

/** This Mac's address in Tailscale, where the Windows PC finds the container. */
function ownAddress(): string {
  const p = Bun.spawnSync(["/Applications/Tailscale.app/Contents/MacOS/Tailscale", "ip", "-4"], { env: { ...process.env, TAILSCALE_BE_CLI: "1" } });
  const found = p.stdout.toString().trim();
  if (!/^100\./.test(found)) throw new Error("Tailscale does not run on this Mac");
  return found;
}
