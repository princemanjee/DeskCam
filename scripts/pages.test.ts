// Runs scripts/pages.ts in a throwaway repository whose origin is a local bare repository.
import { afterEach, beforeEach, expect, setDefaultTimeout, test } from "bun:test";
import { cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

// Each test starts dozens of git processes. On a busy PC that can pass the usual 5 seconds.
setDefaultTimeout(30_000);

let dir: string, repo: string, origin: string;

function git(cwd: string, ...args: string[]): string {
  const p = Bun.spawnSync(["git", ...args], { cwd });
  if (p.exitCode !== 0) throw new Error(`git ${args.join(" ")}: ${p.stderr}`);
  return p.stdout.toString().trim();
}

function pages(...args: string[]) {
  const p = Bun.spawnSync([process.execPath, "scripts/pages.ts", ...args], { cwd: repo });
  return { code: p.exitCode, text: p.stdout.toString() + p.stderr.toString() };
}

const published = () => git(origin, "for-each-ref", "--format=%(objectname)", "refs/heads/gh-pages");
const publishedFiles = () => git(origin, "ls-tree", "-r", "--name-only", "gh-pages").split("\n").sort();

beforeEach(() => {
  dir = mkdtempSync(join(tmpdir(), "deskcam-pages-"));
  repo = join(dir, "repo");
  origin = join(dir, "origin.git");
  mkdirSync(join(repo, "scripts"), { recursive: true });
  mkdirSync(join(repo, "site"));
  cpSync(join(import.meta.dir, "pages.ts"), join(repo, "scripts", "pages.ts"));
  writeFileSync(join(repo, "site", "index.html"), "<h1>one</h1>\n");
  git(dir, "init", "--bare", origin);
  git(repo, "init");
  git(repo, "config", "user.name", "Test");
  git(repo, "config", "user.email", "test@example.invalid");
  git(repo, "remote", "add", "origin", origin);
});

afterEach(() => rmSync(dir, { recursive: true, force: true }));

test("build writes the site and turns Jekyll off", () => {
  expect(pages("build").code).toBe(0);
  expect(readFileSync(join(repo, "build", "site", "index.html"), "utf8")).toBe("<h1>one</h1>\n");
  expect(existsSync(join(repo, "build", "site", ".nojekyll"))).toBe(true);
});

test("build drops files that are no longer in site/", () => {
  writeFileSync(join(repo, "site", "old.css"), "a{}");
  pages("build");
  rmSync(join(repo, "site", "old.css"));
  pages("build");
  expect(existsSync(join(repo, "build", "site", "old.css"))).toBe(false);
});

test("publish without --yes lists the files and sends nothing", () => {
  const { code, text } = pages("publish");
  expect(code).toBe(0);
  expect(text).toContain("index.html");
  expect(text).toContain(".nojekyll");
  expect(text).toContain("Nothing was sent");
  expect(published()).toBe("");
});

test("a mistyped option fails and sends nothing", () => {
  expect(pages("publish", "--yse").code).not.toBe(0);
  expect(pages("publish", "--yes", "--dry-run").code).not.toBe(0);
  expect(published()).toBe("");
});

test("publish --yes sends only the built site to gh-pages", () => {
  writeFileSync(join(repo, "secret.txt"), "not part of the site");
  expect(pages("publish", "--yes").code).toBe(0);
  expect(publishedFiles()).toEqual([".nojekyll", "index.html"]);
  expect(git(origin, "show", "gh-pages:index.html")).toBe("<h1>one</h1>");
  // The repository it was run from keeps its index and branches.
  expect(git(repo, "diff", "--cached", "--name-only")).toBe("");
  expect(git(repo, "for-each-ref")).not.toContain("refs/heads/gh-pages");
});

test("publishing again adds a commit on top, and only when something changed", () => {
  pages("publish", "--yes");
  const first = published();

  const same = pages("publish", "--yes");
  expect(same.code).toBe(0);
  expect(same.text).toContain("already");
  expect(published()).toBe(first);

  writeFileSync(join(repo, "site", "index.html"), "<h1>two</h1>\n");
  expect(pages("publish", "--yes").code).toBe(0);
  expect(git(origin, "rev-parse", "gh-pages^")).toBe(first);
  expect(git(origin, "show", "gh-pages:index.html")).toBe("<h1>two</h1>");
});

test("publish continues a gh-pages branch this clone has never seen", () => {
  pages("publish", "--yes");
  const first = published();
  rmSync(join(repo, ".git"), { recursive: true, force: true });
  git(repo, "init");
  git(repo, "config", "user.name", "Test");
  git(repo, "config", "user.email", "test@example.invalid");
  git(repo, "remote", "add", "origin", origin);
  writeFileSync(join(repo, "site", "index.html"), "<h1>two</h1>\n");
  expect(pages("publish", "--yes").code).toBe(0);
  expect(git(origin, "rev-parse", "gh-pages^")).toBe(first);
});
