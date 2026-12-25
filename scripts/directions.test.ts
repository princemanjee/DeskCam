// Every computer that runs DeskCam sends to and receives from every other one, so no page, guide or About dialog may say
// that one of them cannot. What a Mac really is not, is a camera for call apps: that has to stay.
import { expect, test } from "bun:test";
import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dir, "..");
const guides = readdirSync(join(root, "docs", "guides")).map((name) => `docs/guides/${name}`);
const pages = ["README.md", "docs/about.md", "docs/spec.md", "docs/protocol.md", "site/index.html", ...guides];
const text = (page: string) => readFileSync(join(root, page), "utf8");

const wrong = [
  /\b(?:Windows|PC|Mac|Linux)(?: app| computer)? (?:cannot|can not|can't|does not|only) (?:send|receive)/i,
  /\bonly the (?:Mac|PC|Windows app|Linux app) (?:sends|receives)/i,
  /\bThe Mac app sends, the Windows app receives/i,
  /\bcan send (?:the|that|its) picture to DeskCam on your Windows PC/i,
  /\bsends (?:the|that|its) picture to (?:DeskCam on )?your (?:Windows )?PC/i,
];

test("no page says that a computer cannot send or receive", () => {
  const found = pages.flatMap((page) => wrong.flatMap((rule) => text(page).match(rule)?.[0] ?? []).map((words) => `${page}: ${words}`));
  expect(found).toEqual([]);
});

test("the tables of which app does what say yes to sending and receiving on all three", () => {
  const cells = (page: string) =>
    text(page)
      .split("\n")
      .filter((line) => /^\s*(?:\| |<tr><th scope="row">)(?:Sends?|Receives?) (?:to|from) (?:your other|another) computer/.test(line))
      .map((line) => line.replace(/^\s*\| [^|]*\||<tr><th[^>]*>.*?<\/th>/, "").match(/\b(?:Yes|No)\b/g));
  expect(cells("site/index.html")).toEqual([["Yes", "Yes", "Yes"], ["Yes", "Yes", "Yes"]]);
  expect(cells("docs/guides/user-guide.md")).toEqual([["Yes", "Yes", "Yes"], ["Yes", "Yes", "Yes"]]);
});
