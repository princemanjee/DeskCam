// DeskCam runs on Windows, the Mac and Linux. No page, guide or About dialog may say that it is only for the first two,
// each page that offers the Linux app also says that it never ran on a real computer, and every download link is a file
// of one release.
import { expect, test } from "bun:test";
import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dir, "..");
const guides = readdirSync(join(root, "docs", "guides")).map((name) => `docs/guides/${name}`);
const pages = ["README.md", "docs/about.md", "docs/spec.md", "docs/protocol.md", "docs/releasing.md", "site/index.html", ...guides];
const text = (page: string) => readFileSync(join(root, page), "utf8");

/** Words that name the other two systems as all that there is. Right only where Linux is named in the same line. */
const both = [
  /\b(?:PCs?|Windows)(?: 11)?(?: app)?,? (?:and|or) (?:on )?(?:the |a |an |another )?(?:Macs?|macOS)\b/i,
  /\bMacs?,? (?:and|or) (?:on )?(?:the |a |an |another )?(?:Windows|PCs?)\b/i,
  /\bPC to Mac\b/i,
  /\b(?:two|both) apps\b(?! (?:that )?open)/i,
  /\bboth systems\b/i,
  /\bWindows(?: 11)? only\b/i,
  /\bonly (?:on|for) Windows\b/i,
];
/** A row of a table that is about these two alone: how to measure between them, or what was measured. */
const right = /^ *\| (?:PC|Mac|That other PC)(?: to (?:PC|Mac))? \| /;

function leavesOutLinux(page: string): string[] {
  return page.split("\n").flatMap((line, i) => {
    if (/\bLinux\b/.test(line) || right.test(line)) return [];
    const words = both.flatMap((rule) => line.match(rule)?.[0] ?? [])[0];
    return words ? [`${i + 1}: ${words}`] : [];
  });
}

test("no page says that DeskCam is only for Windows and the Mac", () => {
  expect(pages.flatMap((page) => leavesOutLinux(text(page)).map((found) => `${page}:${found}`))).toEqual([]);
});

test("words that leave Linux out are found, and others are not", () => {
  expect(leavesOutLinux("Fine.\nOnly your own Windows PCs and Macs are listed.")).toEqual(["2: PCs and Macs"]);
  expect(leavesOutLinux("The camera works on Windows 11 only.")).toHaveLength(1);
  expect(leavesOutLinux("Pick a Mac or a Windows PC.")).toHaveLength(1);
  expect(leavesOutLinux("Your PCs, Macs and Linux computers.\nOn Windows, click it. On the Mac, too.")).toEqual([]);
});

test("every table with a column for Windows and one for the Mac has one for Linux", () => {
  const heads = pages.flatMap((page) =>
    text(page).split("\n").filter((line) => /^\s*(?:\| \||<thead>).*Windows.*\bMac\b/.test(line)).map((line) => `${page}: ${line}`));
  expect(heads.length).toBeGreaterThan(3);
  expect(heads.filter((line) => !/Linux/.test(line))).toEqual([]);
});

test("a page that offers the Linux app says that it never ran on a real computer", () => {
  const offers = ["README.md", "site/index.html", "docs/guides/quick-start.md", "docs/guides/install.md", "docs/guides/user-guide.md"];
  expect(offers.filter((page) => !/\b(?:never|not)\b[^.]*\breal Linux computer\b/i.test(text(page)))).toEqual([]);
});

test("every download link is a file of the release that all of them name, and there is one for each system", () => {
  const links = pages.flatMap((page) => [...text(page).matchAll(/\/DeskCam\/releases\/download\/v([^/]+)\/([^)"\s]+)/g)].map((m) => ({ page, version: m[1]!, file: m[2]! })));
  const versions = [...new Set(links.map((l) => l.version))];
  expect(versions).toHaveLength(1);
  const files = [...text(`docs/releases/${versions[0]}.md`).matchAll(/^\| `([^`]+)` \|/gm)].map((m) => m[1]!);
  expect(files).toHaveLength(3);
  expect(links.filter((l) => !files.includes(l.file))).toEqual([]);
  for (const page of ["README.md", "site/index.html", "docs/guides/quick-start.md", "docs/guides/install.md"])
    expect({ page, files: [...new Set(links.filter((l) => l.page === page).map((l) => l.file))].sort() }).toEqual({ page, files: [...files].sort() });
  // The commands name the same file, and the README the same notes.
  const named = pages.flatMap((page) => text(page).match(/\bDeskCam-\d[\w.-]*\.(?:zip|deb)\b/g) ?? []);
  expect(named.filter((name) => !files.includes(name))).toEqual([]);
  expect(text("README.md")).toContain(`docs/releases/${versions[0]}.md`);
});
