// `bun run linux:check`, on the Mac: runs `bun run check` for Linux in a container that has a copy of this
// folder. Nothing in the folder changes. The container and its image are removed at the end, also after a
// failure; only Docker's build cache stays, which makes the next run quick.
import { resolve } from "node:path";

if (process.platform !== "darwin") {
  console.error("linux:check is for the Mac. On Linux, use: bun run check");
  process.exit(1);
}

const root = resolve(import.meta.dir, "..");
const name = `deskcam-linux-check-${process.pid}`;

async function docker(...args: string[]): Promise<number> {
  return Bun.spawn(["docker", ...args], { cwd: root, stdin: "ignore", stdout: "inherit", stderr: "inherit" }).exited;
}

// Ctrl+C reaches docker too and ends what it does; the image is then still removed below.
process.on("SIGINT", () => {});

let code = await docker("build", "--file", "linux/Dockerfile", "--tag", name, ".");
if (code === 0) {
  // Six compilers at a time, or they take all the memory that the containers of this Mac share.
  code = await docker("run", "--rm", "--init", "--env", "CMAKE_BUILD_PARALLEL_LEVEL=6", "--name", name, name);
  const removed = await docker("image", "rm", name);
  code ||= removed;
}
process.exit(code);
