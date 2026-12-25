// Makes the download for the system it runs on, from a clean checkout of the current commit:
//   bun run release   build/release/DeskCam-<version>-<system>.zip, and its SHA-256 beside it
//   bun run release --linux   on the Mac: the same for Linux, DeskCam-<version>-linux-x64.deb
// It publishes nothing. All steps of a release: docs/releasing.md.
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, realpathSync, rmSync, writeFileSync } from "node:fs";
import { homedir, tmpdir } from "node:os";
import { basename, join, resolve } from "node:path";
import { version } from "../package.json";

const root = resolve(import.meta.dir, "..");
const out = join(root, "build", "release");
const isMac = process.platform === "darwin";
const isLinux = process.argv.includes("--linux"); // The download for Linux, which containers on the Mac build and check.

function stop(why: string): never {
  throw new Error(why);
}

/** Runs a command and returns what it wrote, or shows that while it runs. */
function run(cmd: string[], cwd: string, show = false): string {
  const p = Bun.spawnSync(cmd, { cwd, stdout: show ? "inherit" : "pipe", stderr: "inherit" });
  if (p.exitCode !== 0) stop(`failed (${p.exitCode}): ${cmd.join(" ")}`);
  return p.stdout?.toString().trim() ?? "";
}

/** A program must not tell whose computer it was built on. */
function checkPaths(program: string, work: string) {
  const bytes = readFileSync(program);
  for (const path of [homedir(), basename(work)])
    for (const coding of ["utf8", "utf16le"] as const)
      if (bytes.includes(Buffer.from(path, coding))) stop(`${basename(program)} contains the path ${path}`);
}

/** The files as they are in the zip, at its top, so that extracting it makes one folder and not two. */
function packWindows(checkout: string, work: string, zip: string) {
  const files = join(work, "files");
  mkdirSync(files);
  for (const file of ["DeskCam.exe", "deskcam_source.dll"]) copyFileSync(join(checkout, "build", file), join(files, file));
  const text = (from: string, to: string) =>
    writeFileSync(join(files, to), readFileSync(join(checkout, from), "utf8").replaceAll("VERSION", version).replaceAll("\n", "\r\n"));
  text("docs/releases/windows-read-me.txt", "Read me.txt");
  writeFileSync(join(files, "LICENSE.txt"), readFileSync(join(checkout, "LICENSE"), "utf8").replaceAll("\n", "\r\n"));
  const tar = join(process.env.SystemRoot ?? "C:/Windows", "System32", "tar.exe"); // Another tar may not make a zip.
  const names = readdirSync(files);
  run([tar, "-a", "-c", "-f", zip, "-C", files, ...names], work);

  const unpacked = join(work, "unpacked");
  mkdirSync(unpacked);
  run([tar, "-x", "-f", zip, "-C", unpacked], work);
  if (readdirSync(unpacked).join() !== names.join()) stop("the zip does not hold the files that were put in it");
  for (const name of names) if (!readFileSync(join(unpacked, name)).equals(readFileSync(join(files, name)))) stop(`${name} is not the same in the zip`);
  for (const name of ["DeskCam.exe", "deskcam_source.dll"]) checkPaths(join(unpacked, name), work);
  if (!readFileSync(join(unpacked, "DeskCam.exe")).includes(Buffer.from(version, "utf16le"))) stop(`DeskCam.exe is not version ${version}`);
}

/** The package as `bun run linux:package` makes it, after looking at what is in it. */
function packLinux(checkout: string, _work: string, deb: string) {
  run([process.execPath, "run", "linux:package"], checkout, true);
  const made = join(checkout, "build", "linux");
  const want = `deskcam_${version.replace("-", "~")}_amd64.deb`;
  if (readdirSync(made).join() !== want) stop(`${made} does not hold ${want} alone`);
  copyFileSync(join(made, want), deb);
}

function packMac(checkout: string, work: string, zip: string) {
  run(["ditto", "-c", "-k", "--keepParent", "--norsrc", "--noextattr", join(checkout, "build", "DeskCam.app"), zip], work);

  const unpacked = join(work, "unpacked");
  run(["ditto", "-x", "-k", zip, unpacked], work);
  if (readdirSync(unpacked).join() !== "DeskCam.app") stop("the zip does not hold DeskCam.app alone");
  const app = join(unpacked, "DeskCam.app");
  run(["codesign", "--verify", "--strict", app], work);
  checkPaths(join(app, "Contents/MacOS/DeskCam"), work);
  const its = run(["plutil", "-extract", "CFBundleShortVersionString", "raw", join(app, "Contents/Info.plist")], work);
  if (its !== version) stop(`DeskCam.app is version ${its}, not ${version}`);
  if (!existsSync(join(app, "Contents/Resources/LICENSE.txt"))) stop("DeskCam.app has no licence in it");
}

if (isLinux && !isMac) stop("The download for Linux is made on the Mac.");
if (!isMac && process.platform !== "win32") stop("Downloads are made on Windows and on the Mac, also the one for Linux.");
if (run(["git", "status", "--porcelain"], root)) stop("Commit your changes first: the download is made from the commit.");
if (!existsSync(join(root, "docs", "releases", `${version}.md`))) stop(`Write docs/releases/${version}.md first.`);

const commit = run(["git", "rev-parse", "HEAD"], root);
const name = `DeskCam-${version}-${isLinux ? "linux-x64.deb" : `${isMac ? "mac" : "windows"}-${process.arch}.zip`}`;
const work = realpathSync(mkdtempSync(join(tmpdir(), "deskcam-release-")));
try {
  const checkout = join(work, "DeskCam");
  run(["git", "clone", "--quiet", "--no-checkout", root, checkout], work);
  run(["git", "checkout", "--quiet", "--detach", commit], checkout);
  run([process.execPath, "run", isLinux ? "linux:check" : "check"], checkout, true);

  const file = join(work, name);
  (isLinux ? packLinux : isMac ? packMac : packWindows)(checkout, work, file);

  mkdirSync(out, { recursive: true });
  const hash = new Bun.CryptoHasher("sha256").update(readFileSync(file)).digest("hex");
  copyFileSync(file, join(out, name));
  writeFileSync(join(out, `${name}.sha256`), `${hash}  ${name}\n`);
  console.log(`\n${join(out, name)}\nSHA-256 ${hash}\nfrom commit ${commit}. Nothing was published.`);
} finally {
  rmSync(work, { recursive: true, force: true, maxRetries: 10, retryDelay: 500 });
}
