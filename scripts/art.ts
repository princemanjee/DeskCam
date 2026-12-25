// Makes the pictures and diagrams of the site. Run it again after a change here, in diagrams.ts or in images/.
//   bun run site:art      images/*.jpg -> site/img/*.webp, and the diagrams -> site/img/diagrams/*.svg
// Needs cwebp (macOS: brew install webp). The results are committed, so that building the site needs neither.
// The picture for shared links, site/img/share.jpg, is made from scripts/share.html: see docs/pages.md.
import { mkdirSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { diagrams } from "./diagrams.ts";

const root = resolve(import.meta.dir, "..");
const to = join(root, "site", "img");

/** crop is x, y, width and height in the original of 2688 x 1512; width is that of the result. */
const pictures: { from: string; to: string; crop?: number[]; width: number }[] = [
  // Without the empty left part: the text of the page stands there.
  { from: "hero-dark", to: "hero-dark", crop: [620, 100, 1980, 1320], width: 1500 },
  { from: "hero-light", to: "hero-light", crop: [620, 100, 1980, 1320], width: 1500 },
  { from: "one-window", to: "one-window", width: 1400 },
  { from: "mac-to-pc", to: "mac-to-pc", width: 1600 },
  // Less empty room above and below the cameras.
  { from: "cameras", to: "cameras", crop: [0, 200, 2688, 1180], width: 1600 },
  // The four of guides-set, each cut so that its object is in the middle.
  { from: "guides-set", to: "guide-quick-start", crop: [71, 94, 1344, 576], width: 1344 },
  { from: "guides-set", to: "guide-install", crop: [1344, 122, 1344, 576], width: 1344 },
  { from: "guides-set", to: "guide-user-guide", crop: [0, 848, 1344, 576], width: 1344 },
  { from: "guides-set", to: "guide-developer-guide", crop: [1344, 848, 1344, 576], width: 1344 },
];

for (const p of pictures) {
  const crop = p.crop ? ["-crop", ...p.crop.map(String)] : [];
  const file = join(to, `${p.to}.webp`);
  const args = ["cwebp", "-quiet", "-q", "82", "-m", "6", "-sharp_yuv", ...crop, "-resize", String(p.width), "0"];
  const run = Bun.spawnSync([...args, join(root, "images", `${p.from}.jpg`), "-o", file]);
  if (run.exitCode !== 0) throw new Error(`cwebp could not make ${file}: ${run.stderr}`);
  console.log(`${p.to}.webp  ${Bun.file(file).size} bytes`);
}

mkdirSync(join(to, "diagrams"), { recursive: true });
for (const [name, svg] of Object.entries(diagrams)) writeFileSync(join(to, "diagrams", `${name}.svg`), svg);
console.log(`${Object.keys(diagrams).length} diagrams`);
