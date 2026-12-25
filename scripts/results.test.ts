// The results of each Task are in a file of their own under docs/verification/, so that two Tasks do not
// conflict. docs/verification.md is only the index.

import { expect, test } from "bun:test";
import { existsSync, readdirSync, readFileSync } from "node:fs";
import { dirname, join } from "node:path";

const docs = join(import.meta.dir, "..", "docs");
const results = readdirSync(join(docs, "verification")).map((name) => join(docs, "verification", name));
const index = join(docs, "verification.md");

test("docs/verification.md holds no results of its own", () => {
  // A result begins with a "# " heading. The only one here is the title.
  expect(readFileSync(index, "utf8").match(/^# .*/gm)).toEqual(["# What was tried, and how"]);
});

test("every link in the results and their index leads to a file", () => {
  const broken = [index, ...results].flatMap((file) =>
    [...readFileSync(file, "utf8").matchAll(/\]\(([^)#]+)(?:#[^)]*)?\)/g)]
      .map((link) => link[1]!)
      .filter((target) => !/^https?:/.test(target) && !existsSync(join(dirname(file), target)))
      .map((target) => `${file}: ${target}`),
  );
  expect(broken).toEqual([]);
});
