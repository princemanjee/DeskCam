// Runs scripts/pages.ts in a throwaway repository whose origin is a local bare repository.
import { afterEach, beforeEach, expect, setDefaultTimeout, test } from "bun:test";
import { cpSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { diagrams } from "./diagrams.ts";
import { buildGuides, checkLinks, googleTag, guides, inlineDiagrams, sizeOf } from "./guides.ts";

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

/** A page with the parts that the guides take from it. */
const page = (text: string) => `<head>
<!--head-->
<link rel="stylesheet" href="style.css">
<!--/head-->
</head>
<!--top-->
<nav>${guides.map((g) => `<a href="${g.file}.html">${g.name}</a>`).join("")}</nav>
<!--/top-->
<h1>${text}</h1>
<!--foot-->
<footer>the foot</footer>
<!--/foot-->
`;
const guide = (name: string, text: string) => writeFileSync(join(repo, "docs", "guides", `${name}.md`), text);
const built = (file: string) => readFileSync(join(repo, "build", "site", file), "utf8");
const siteFiles = [".nojekyll", "developer-guide.html", "index.html", "install.html", "quick-start.html", "style.css", "user-guide.html"];

const published = () => git(origin, "for-each-ref", "--format=%(objectname)", "refs/heads/gh-pages");
const publishedFiles = () => git(origin, "ls-tree", "-r", "--name-only", "gh-pages").split("\n").sort();

beforeEach(() => {
  dir = mkdtempSync(join(tmpdir(), "deskcam-pages-"));
  repo = join(dir, "repo");
  origin = join(dir, "origin.git");
  mkdirSync(join(repo, "scripts"), { recursive: true });
  mkdirSync(join(repo, "site"));
  mkdirSync(join(repo, "docs", "guides"), { recursive: true });
  for (const script of ["pages.ts", "guides.ts"]) cpSync(join(import.meta.dir, script), join(repo, "scripts", script));
  writeFileSync(join(repo, "site", "index.html"), page("one"));
  writeFileSync(join(repo, "site", "style.css"), "body { margin: 0 }\n");
  for (const g of guides) guide(g.file, `# ${g.name}\n\nAbout it.\n`);
  git(dir, "init", "--bare", origin);
  git(repo, "init");
  git(repo, "config", "user.name", "Test");
  git(repo, "config", "user.email", "test@example.invalid");
  git(repo, "remote", "add", "origin", origin);
});

afterEach(() => rmSync(dir, { recursive: true, force: true }));

test("build writes the site and turns Jekyll off", () => {
  expect(pages("build").code).toBe(0);
  expect(built("index.html")).toBe(page("one"));
  expect(existsSync(join(repo, "build", "site", ".nojekyll"))).toBe(true);
});

test("build drops files that are no longer in site/", () => {
  writeFileSync(join(repo, "site", "old.css"), "a{}");
  pages("build");
  rmSync(join(repo, "site", "old.css"));
  pages("build");
  expect(existsSync(join(repo, "build", "site", "old.css"))).toBe(false);
});

test("a guide becomes a page with the top bar and foot of the site", () => {
  guide("install", "# Install\n\n[Quick Start](quick-start.md) | **Install** | [User Guide](user-guide.md) | [Developer Guide](developer-guide.md)\n\nHow to install.\n\n- [On Windows](#on-windows)\n\n## On Windows\n\nSee [the menu](user-guide.md#the-menu), [the script](../../scripts/pages.ts) and [docs](../guides).\n\n| a | b |\n| --- | --- |\n| 1 | 2 |\n");
  guide("user-guide", "# User Guide\n\n## The menu\n\nText.\n");
  const { code, text } = pages("build");
  expect(text).not.toContain("not built");
  expect(code).toBe(0);
  const html = built("install.html");
  expect(html).toContain('<a href="install.html" aria-current="page">');
  expect(html).toContain("the foot");
  expect(html).toContain('content="How to install."');
  expect(html).toContain('<a href="user-guide.html#the-menu">');
  expect(html).toContain('href="https://github.com/princemanjee/DeskCam/blob/main/scripts/pages.ts"');
  expect(html).toContain('href="https://github.com/princemanjee/DeskCam/tree/main/docs/guides"');
  // Once in "On this page", and not a second time from the Markdown's own list or row of guides.
  expect(html.match(/<a href="#on-windows">/g)).toHaveLength(1);
  expect(html).not.toContain("<strong>Install</strong>");
  expect(html).not.toContain('.md"');
});

test("a missing guide, a dead link and anything loaded from outside stop the build and the publishing", () => {
  const broken = (what: string) => {
    for (const args of [["build"], ["publish", "--yes"]]) {
      const { code, text } = pages(...args);
      expect(code).toBe(1);
      expect(text).toContain(what);
    }
    expect(published()).toBe("");
  };
  guide("install", "# Install\n\n[x](gone.md)\n");
  broken("gone.md");
  guide("install", "# Install\n\n[x](user-guide.md#gone)\n");
  broken("user-guide.html#gone has no such heading");
  rmSync(join(repo, "docs", "guides", "install.md"));
  broken("install.md is missing");
  guide("install", "# Install\n");
  writeFileSync(join(repo, "site", "style.css"), '@import "https://fonts.example/a.css";');
  broken("from outside the site");
  writeFileSync(join(repo, "site", "style.css"), "a { background: url(/top.png) }");
  broken("would leave /DeskCam/");
});

test("a diagram is drawn in the page, and a guide's picture stands beside its title", () => {
  const real = resolve(import.meta.dir, "..", "site", "img");
  mkdirSync(join(repo, "site", "img", "diagrams"), { recursive: true });
  for (const name of ["one-pc", "one-pc-narrow"]) cpSync(join(real, "diagrams", `${name}.svg`), join(repo, "site", "img", "diagrams", `${name}.svg`));
  cpSync(join(real, "guide-install.webp"), join(repo, "site", "img", "guide-install.webp"));
  guide("install", "# Install\n\n![A box](../../site/img/guide-install.webp)\n\nHow to install.\n\n![The way](../../site/img/diagrams/one-pc.svg)\n");
  const { code, text } = pages("build");
  expect(text).not.toContain("not built");
  expect(code).toBe(0);
  const html = built("install.html");
  expect(html).toContain('<header class="cover">');
  expect(html).toMatch(/<img[^>]*src="img\/guide-install\.webp"[^>]*width="1344" height="576"/);
  expect(html).toContain('content="How to install."');
  expect(html).toContain('<span class="diagram" role="img" aria-label="The way"><svg class="roomy"');
  expect(html).toContain('<svg class="narrow"');
  expect(html).not.toContain("<style>");
});

test("a picture without a size or a text for screen readers stops the build", () => {
  writeFileSync(join(repo, "site", "index.html"), `${page("one")}<img src="style.css">`);
  const { code, text } = pages("build");
  expect(code).toBe(1);
  expect(text).toContain("has no width and height");
  expect(text).toContain("has no alt text");
});

test("the committed diagrams are the ones that scripts/diagrams.ts draws", () => {
  const at = (name: string) => join(import.meta.dir, "..", "site", "img", "diagrams", `${name}.svg`);
  for (const [name, svg] of Object.entries(diagrams)) expect(readFileSync(at(name), "utf8")).toBe(svg);
});

test("the real site: every link inside it works, and only the Google tag comes from elsewhere, on every page", () => {
  const root = resolve(import.meta.dir, "..");
  const out = join(dir, "real");
  cpSync(join(root, "site"), out, { recursive: true });
  expect(buildGuides(root, out)).toEqual([]);
  expect(checkLinks(out)).toEqual([]);
  for (const name of ["index", ...guides.map((g) => g.file)]) {
    expect(readFileSync(join(out, `${name}.html`), "utf8").split(`<script async src="${googleTag}"></script>`)).toHaveLength(2);
  }
  // "On this page" is beside each guide, so the Markdown's own list of headings is not in the text again.
  for (const g of guides) expect(readFileSync(join(out, `${g.file}.html`), "utf8").split('<main class="prose glass" id="main">')[1]).not.toMatch(/<li>\s*(?:<p>)?<a href="#[^"]*">[^<]*<\/a>(?:<\/p>)?\s*<\/li>/);
  // The sizes written in the page are those of the files. A diagram has the size of its wide drawing.
  const index = readFileSync(join(root, "site", "index.html"), "utf8");
  const pictures = [...index.matchAll(/<img\b[^>]*\ssrc="([^"]+)" width="(\d+)" height="(\d+)"/g)];
  expect(pictures.length).toBeGreaterThan(10);
  for (const [, src, width, height] of pictures) {
    const size = sizeOf(join(root, "site", src));
    expect(`${src} ${width} x ${height}`).toBe(`${src} ${size.width} x ${size.height}`);
  }
  expect(inlineDiagrams(index, root)).not.toContain("img/diagrams/");
});

// Two browsers lay the pages out, as they break lines and share out columns differently: the Mac's own web view, and
// Chrome where it is installed. Where there is neither, as in the container for Linux, this is not run.
const chrome = [
  "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
  `${process.env.ProgramFiles}\\Google\\Chrome\\Application\\chrome.exe`,
  "/usr/bin/google-chrome",
].find((path) => existsSync(path));
const browsers = { "the Mac's web view": process.platform === "darwin" ? "webkit" : undefined, Chrome: chrome && { type: "chrome", path: chrome } };

for (const [browser, backend] of Object.entries(browsers))
  test.skipIf(!backend)(`in ${browser} no table is wider than its box and no name is broken, from a phone to a desktop`, async () => {
    const root = resolve(import.meta.dir, "..");
    const out = join(dir, "real");
    cpSync(join(root, "site"), out, { recursive: true });
    expect(buildGuides(root, out)).toEqual([]);
    writeFileSync(join(out, "wrong.html"), `<div style="width:200px;overflow:auto"><table><tr><td><div style="width:300px">x</div></td></tr></table></div>
      <main><p style="width:60px;overflow-wrap:anywhere"><code>deskcam_source.dll</code></p></main><img src="gone.webp">`);
    const missing: string[] = [];
    const server = Bun.serve({
      hostname: "127.0.0.1",
      port: 0,
      fetch(request) {
        const path = new URL(request.url).pathname, file = join(out, path);
        // Without the Google tag: a test is not a visitor.
        if (path.endsWith(".html") && existsSync(file)) return new Response(readFileSync(file, "utf8").replace(googleTag, "data:,"), { headers: { "content-type": "text/html; charset=utf-8" } });
        if (existsSync(file) && statSync(file).isFile()) return new Response(Bun.file(file));
        // Some browsers ask for this one by themselves. All else is named by a page.
        if (path !== "/favicon.ico") missing.push(path);
        return new Response("Not found", { status: 404 });
      },
    });
    /** The tables of a page, what of them sticks out of its box, its cell or the window, and which names are broken. */
    const look = async (file: string, width: number): Promise<{ tables: number; out: string[] }> => {
      await using view = new Bun.WebView({ width, height: 900, backend: backend as "webkit" });
      // A window of Chrome is at least 500 wide. A phone is not.
      if (browser === "Chrome") await view.navigate("about:blank");
      if (browser === "Chrome") await view.cdp("Emulation.setDeviceMetricsOverride", { width, height: 900, deviceScaleFactor: 1, mobile: false });
      await view.navigate(`${server.url}${file}`);
      const seen = await view.evaluate(`document.fonts.ready.then(() => {
        const tables = [...document.querySelectorAll("table")], out = [];
        if (innerWidth !== ${width}) out.push("the window is " + innerWidth + " wide");
        if (document.documentElement.scrollWidth > innerWidth) out.push("the page is " + document.documentElement.scrollWidth + " wide");
        for (const table of tables) {
          const box = table.parentElement, edge = Math.min(box.getBoundingClientRect().right, innerWidth) + 1;
          const name = table.textContent.trim().split(/\\s+/).join(" ").slice(0, 40);
          if (box.scrollWidth > box.clientWidth + 1) out.push(name + ": " + box.scrollWidth + " in a box of " + box.clientWidth);
          for (const cell of table.querySelectorAll("th, td"))
            if (cell.getClientRects().length && (cell.getBoundingClientRect().right > edge || cell.scrollWidth > cell.clientWidth + 1))
              out.push(name + ": cut off: " + cell.textContent.slice(0, 40));
        }
        // A line may end after a slash, a hyphen or a space, never inside a word such as "deskcam_source.dll".
        for (const code of document.querySelectorAll("main :not(pre) > code")) {
          const range = document.createRange(), block = code.closest("td, li, p, h1, h2, h3, h4");
          if (block && code.getBoundingClientRect().right > block.getBoundingClientRect().right + 1) out.push("sticks out: " + code.textContent);
          for (const text of code.childNodes)
            for (const word of (text.data ?? "").matchAll(/[^ \\/\\\\-]+/g)) {
              range.setStart(text, word.index);
              range.setEnd(text, word.index + word[0].length);
              if (new Set([...range.getClientRects()].map((r) => Math.round(r.top))).size > 1) out.push("broken: " + word[0]);
            }
        }
        return JSON.stringify({ tables: tables.length, out });
      })`);
      return JSON.parse(seen as string);
    };
    try {
      expect((await fetch(`${server.url}favicon.ico`)).status).toBe(404);
      expect(missing).toEqual([]);
      const wrong = (await look("wrong.html", 390)).out.join();
      expect(wrong).toContain("in a box of");
      expect(wrong).toContain("broken: deskcam_source.dll");
      expect(missing.splice(0)).toContain("/gone.webp");
      const found: string[] = [];
      let tables = 0;
      for (const file of ["index.html", ...guides.map((g) => `${g.file}.html`)])
        for (const width of [390, 768, 1024, 1440]) {
          const seen = await look(file, width);
          tables += seen.tables;
          found.push(...seen.out.map((what) => `${file} at ${width}: ${what}`));
        }
      expect(tables).toBeGreaterThan(20);
      expect(found).toEqual([]);
      expect(missing).toEqual([]);
    } finally {
      await server.stop(true);
    }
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
  expect(publishedFiles()).toEqual(siteFiles);
  expect(git(origin, "show", "gh-pages:index.html")).toContain("<h1>one</h1>");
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

  writeFileSync(join(repo, "site", "index.html"), page("two"));
  expect(pages("publish", "--yes").code).toBe(0);
  expect(git(origin, "rev-parse", "gh-pages^")).toBe(first);
  expect(git(origin, "show", "gh-pages:index.html")).toContain("<h1>two</h1>");
});

test("publish continues a gh-pages branch this clone has never seen", () => {
  pages("publish", "--yes");
  const first = published();
  rmSync(join(repo, ".git"), { recursive: true, force: true });
  git(repo, "init");
  git(repo, "config", "user.name", "Test");
  git(repo, "config", "user.email", "test@example.invalid");
  git(repo, "remote", "add", "origin", origin);
  writeFileSync(join(repo, "site", "index.html"), page("two"));
  expect(pages("publish", "--yes").code).toBe(0);
  expect(git(origin, "rev-parse", "gh-pages^")).toBe(first);
});
