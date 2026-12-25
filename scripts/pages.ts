// The GitHub Pages site. No GitHub Actions workflow of ours: the built files are pushed as a branch.
//   bun run site:build               site/ and docs/guides/ -> build/site/
//   bun run site:serve               build, then show it at http://localhost:4173/DeskCam/, as on the web
//   bun run site:publish             build, then list what would be sent; sends nothing
//   bun run site:publish --yes       build, then push those files to the gh-pages branch of origin
// Publishing does not turn Pages on. A published Pages site can be read by anyone.
import { cpSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { buildGuides, checkLinks, inlineDiagrams } from "./guides.ts";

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
  const index = join(out, "index.html");
  writeFileSync(index, inlineDiagrams(readFileSync(index, "utf8"), root));
  const problems = [...buildGuides(root, out), ...checkLinks(out)];
  if (problems.length > 0) {
    console.error(`The site was not built:\n${problems.map((p) => `  ${p}`).join("\n")}`);
    process.exit(1);
  }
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
} else if (command === "serve" && options.length === 0) {
  build();
  const server = Bun.serve({
    hostname: "127.0.0.1",
    port: Number(process.env.PORT ?? 4173),
    fetch(request) {
      const path = decodeURIComponent(new URL(request.url).pathname);
      if (!path.startsWith("/DeskCam/") || path.includes("..")) return new Response("Not found", { status: 404 });
      let file = join(out, path.slice("/DeskCam/".length));
      if (path.endsWith("/")) file = join(file, "index.html");
      return existsSync(file) && statSync(file).isFile() ? new Response(Bun.file(file)) : new Response("Not found", { status: 404 });
    },
  });
  console.log(`${server.url}DeskCam/   Ctrl+C stops it.`);
} else if (command === "publish" && (options.length === 0 || yes)) {
  const files = build();
  console.log(`To the ${branch} branch of ${git(["remote", "get-url", "origin"])}:`);
  for (const file of files) console.log(`  ${file}  (${statSync(join(out, file)).size} bytes)`);
  console.log("A GitHub Pages site can be read by anyone, also when its repository is private.");
  if (yes) push(files);
  else console.log("Nothing was sent. To send these files: bun run site:publish --yes");
} else {
  console.error("usage: bun scripts/pages.ts build | serve | publish [--yes]");
  process.exit(2);
}
