// The GitHub Pages site. No GitHub Actions workflow of ours: the built files are pushed as a branch.
//   bun run pages:build              site/ -> build/site/
//   bun run pages:publish            build, then list what would be sent; sends nothing
//   bun run pages:publish --yes      build, then push those files to the gh-pages branch of origin
// Publishing does not turn Pages on. A published Pages site can be read by anyone.
import { cpSync, mkdirSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dir, "..");
const site = join(root, "site");
const out = join(root, "build", "site");
const branch = "gh-pages";

function git(args: string[], env: Record<string, string> = {}): string {
  const p = Bun.spawnSync(["git", ...args], { cwd: root, env: { ...process.env, ...env } });
  if (p.exitCode !== 0) {
    console.error(`git ${args.join(" ")} failed:\n${p.stderr}`);
    process.exit(p.exitCode || 1);
  }
  return p.stdout.toString().trim();
}

function build(): string[] {
  rmSync(out, { recursive: true, force: true });
  mkdirSync(out, { recursive: true });
  cpSync(site, out, { recursive: true });
  // Serve the files as they are.
  writeFileSync(join(out, ".nojekyll"), "");
  return readdirSync(out, { recursive: true, encoding: "utf8" })
    .map((f) => f.replaceAll("\\", "/"))
    .filter((f) => statSync(join(out, f)).isFile())
    .sort();
}

// Commits build/site on top of the remote's gh-pages and pushes it. A separate index file
// keeps the checkout, its index and its branches as they are.
function push(files: string[]) {
  const index = join(root, "build", "pages.index");
  rmSync(index, { force: true });
  const env = { GIT_INDEX_FILE: index };
  for (const file of files) {
    const blob = git(["hash-object", "-w", "--no-filters", join(out, file)]);
    git(["update-index", "--add", "--cacheinfo", `100644,${blob},${file}`], env);
  }
  const tree = git(["write-tree"], env);
  rmSync(index, { force: true });

  const ref = `refs/heads/${branch}`;
  const parent = git(["ls-remote", "origin", ref]).split(/\s/)[0];
  if (parent) {
    git(["fetch", "--quiet", "--no-tags", "origin", ref]);
    if (git(["rev-parse", `${parent}^{tree}`]) === tree) {
      console.log(`origin's ${branch} already holds these files. Nothing was sent.`);
      return;
    }
  }
  const commit = git(["commit-tree", tree, ...(parent ? ["-p", parent] : []), "-m", "Publish site"]);
  git(["push", "--quiet", "origin", `${commit}:${ref}`]);
  console.log(`Sent to ${branch}. Pages itself is turned on in the repository's settings on GitHub.`);
}

const [command, ...options] = process.argv.slice(2);
const yes = options.length === 1 && options[0] === "--yes";

if (command === "build" && options.length === 0) {
  build();
  console.log(`Built ${join(out, "index.html")}`);
} else if (command === "publish" && (options.length === 0 || yes)) {
  const files = build();
  console.log(`To the ${branch} branch of ${git(["remote", "get-url", "origin"])}:`);
  for (const file of files) console.log(`  ${file}  (${statSync(join(out, file)).size} bytes)`);
  console.log("A GitHub Pages site can be read by anyone, also when its repository is private.");
  if (yes) push(files);
  else console.log("Nothing was sent. To send these files: bun run pages:publish --yes");
} else {
  console.error("usage: bun scripts/pages.ts build | publish [--yes]");
  process.exit(2);
}
