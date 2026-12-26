// `bun run linux:package`, on the Mac: makes the package for Linux on x86-64, build/linux/deskcam_<version>_amd64.deb,
// in a container with a copy of this folder.
//   --try [kernel...]   also installs, uses and removes it on fresh Ubuntu 26.04 machines for x86-64 with Secure Boot,
//                       one for each kernel (kLines), all in one container. They are made of software, so it is slow.
//   --deb <file> --try [kernel...]   the same with this package, such as the one of a release. Nothing is made then.
// Nothing in the folder changes but build/linux/. The containers and images are removed at the end, also after a
// failure; only Docker's build cache stays, which makes the next run quick.
import { cpSync, mkdirSync, mkdtempSync, readdirSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";

/** The kernel that Ubuntu's image comes with, the two kernel lines, and what the second one becomes next. */
const kLines = ["as-downloaded", "linux-image-generic", "linux-image-generic-hwe-26.04", "linux-image-generic-hwe-26.04-edge"];

if (process.platform !== "darwin") {
  console.error("linux:package is for the Mac. On Linux, `bun run check` makes the package too, in build/.");
  process.exit(1);
}
const words = process.argv.slice(2);
const given = words[0] === "--deb" ? words.splice(0, 2)[1] : undefined;
const [first, ...lines] = words;
if ((first && first !== "--try") || (process.argv[2] === "--deb" && !(given && first)) || lines.some((line) => !kLines.includes(line))) {
  console.error(`bun run linux:package [[--deb <file>] --try [${kLines.join(" | ")}]...]`);
  process.exit(1);
}

const root = resolve(import.meta.dir, "..");
const out = join(root, "build", "linux");
const name = `deskcam-linux-package-${process.pid}`;

let stopped = false;
process.on("SIGINT", () => (stopped = true)); // Docker gets it too and ends what it does.

async function docker(...args: string[]) {
  if (stopped) throw new Error("stopped");
  const code = await Bun.spawn(["docker", ...args], { cwd: root, stdin: "ignore", stdout: "inherit", stderr: "inherit" }).exited;
  if (code || stopped) throw new Error(`failed (${code}): docker ${args.join(" ")}`);
}

const work = mkdtempSync(join(tmpdir(), "deskcam-package-"));
let code = 0;
try {
  if (given) cpSync(resolve(given), join(work, "deskcam_given.deb"));
  else {
    await docker("build", "--quiet", "--platform", "linux/amd64", "--file", "linux/Dockerfile", "--tag", name, ".");
    // Six compilers at a time, or they take all the memory that the containers of this Mac share.
    await docker("run", "--rm", "--init", "--platform", "linux/amd64", "--env", "CMAKE_BUILD_PARALLEL_LEVEL=6", "--name", name,
      "--volume", `${work}:/made`, name, "sh", "-ec",
      "cmake -S linux -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo > /dev/null; cmake --build build --target deskcam icon_files; "
        + "(cd build && cpack); linux/tests/package.sh build package.json; cp build/deskcam_*.deb /made/");
  }
  const [deb] = readdirSync(work);
  if (!deb) throw new Error("no package was made");
  if (!given) {
    rmSync(out, { recursive: true, force: true });
    mkdirSync(out, { recursive: true });
    cpSync(join(work, deb), join(out, deb));
    console.log(`\n${join(out, deb)}`);
  }

  if (first) {
    const pc = `${name}-pc`;
    cpSync(join(root, "linux/tests/x64"), join(work, "pc"), { recursive: true });
    cpSync(join(root, "linux/tests/installed.sh"), join(work, "pc/installed.sh"));
    await docker("build", "--quiet", "--tag", pc, join(work, "pc"));
    await docker("run", "--rm", "--init", "--name", pc, "--volume", `${join(work, deb)}:/deskcam.deb:ro`, pc, ...(lines.length ? lines : kLines));
  }
} catch (error) {
  console.error(stopped ? "Stopped." : `${error instanceof Error ? error.message : error}`);
  code = 1;
} finally {
  for (const kind of ["", "-pc"]) {
    Bun.spawnSync(["docker", "rm", "--force", name + kind], { stdout: "ignore", stderr: "ignore" });
    Bun.spawnSync(["docker", "image", "rm", "--force", name + kind], { stdout: "ignore", stderr: "ignore" });
  }
  rmSync(work, { recursive: true, force: true });
}
process.exit(code);
