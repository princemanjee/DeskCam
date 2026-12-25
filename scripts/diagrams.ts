// The diagrams of the site, drawn in the page's own colours. scripts/art.ts writes them to site/img/diagrams.
//
// scripts/guides.ts puts them into the pages themselves, so that they take the mode, colours and fonts of the
// page. For that it drops the <style> here, which is only for a diagram shown by itself, as on GitHub.
// A diagram with a second drawing "NAME-narrow" shows that one where there is little room.

const style = `<style>
svg { --ink: #10262b; --quiet: #33494e; --link: #8c2f0c; --rule: #b9c8c8; --well: #e2ebea; --glass-solid: #f4f8f7; background: #f4f8f7; border-radius: 12px;
  --orange: #ff6b3d; --teal: #0c7f86; --yellow: #ffc24b; --on-orange: #1d0a03; --text: "Hanken Grotesk", "Segoe UI", sans-serif; --display: "Archivo", "Segoe UI", sans-serif; }
@media (prefers-color-scheme: dark) { svg { --ink: #f1f5f1; --quiet: #bccdcd; --link: #ffb692; --rule: #3c5157; --well: #1d363d; --glass-solid: #12282e; background: #12282e; } }
</style>`;

const picture = (w: number, h: number, ...parts: string[]) =>
  `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${w} ${h}" width="${w}" height="${h}">\n${style}\n${parts.join("\n")}\n</svg>\n`;

const safe = (text: string) => text.replaceAll("&", "&amp;").replaceAll("<", "&lt;");

type Look = { size?: number; weight?: number; fill?: string; at?: "start" | "middle" | "end"; font?: string };
const text = (x: number, y: number, words: string, { size = 16, weight = 400, fill = "ink", at = "start", font = "text" }: Look = {}) =>
  `<text x="${x}" y="${y}" text-anchor="${at}" style="font:${weight} ${size}px var(--${font});fill:var(--${fill})">${safe(words)}</text>`;

const box = (x: number, y: number, w: number, h: number, fill: string, r = 12, line = "") =>
  `<rect x="${x}" y="${y}" width="${w}" height="${h}" rx="${r}" style="fill:var(--${fill})${line ? `;stroke:var(--${line});stroke-width:1.5` : ""}"/>`;

const dot = (x: number, y: number, r: number, fill: string) => `<circle cx="${x}" cy="${y}" r="${r}" style="fill:var(--${fill})"/>`;
const path = (d: string, stroke = "ink", width = 2, more = "") =>
  `<path d="${d}" style="fill:none;stroke:var(--${stroke});stroke-width:${width};stroke-linecap:round;stroke-linejoin:round${more}"/>`;

/** A straight arrow. Its head is drawn, not a <marker>: that would need an id, which must be unique in a page. */
function arrow(x1: number, y1: number, x2: number, y2: number, { both = false, stroke = "link" } = {}) {
  const angle = Math.atan2(y2 - y1, x2 - x1);
  const head = (x: number, y: number, a: number) =>
    [-1, 1].map((side) => `M${x} ${y}L${(x - 8 * Math.cos(a + side * 0.6)).toFixed(1)} ${(y - 8 * Math.sin(a + side * 0.6)).toFixed(1)}`).join("");
  return path(`M${x1} ${y1}L${x2} ${y2}${head(x2, y2, angle)}${both ? head(x1, y1, angle + Math.PI) : ""}`, stroke, 2.25);
}

type Node = { name: string; about: string; hot?: boolean };
/** One stop on the way of the picture. The hot one is DeskCam's camera. */
function stop(x: number, y: number, w: number, h: number, { name, about, hot }: Node) {
  const fill = hot ? "on-orange" : "ink";
  return [
    box(x, y, w, h, hot ? "orange" : "glass-solid", 12, hot ? "" : "rule"),
    text(x + w / 2, y + h / 2 - 4, name, { weight: 700, at: "middle", fill }),
    text(x + w / 2, y + h / 2 + 16, about, { size: 14, at: "middle", fill: hot ? fill : "quiet" }),
  ].join("\n");
}
const group = (x: number, y: number, w: number, h: number, name: string) =>
  [box(x, y, w, h, "well", 18), text(x + 16, y + 28, name, { size: 15, weight: 700, font: "display" })].join("\n");

// How the picture travels, on one PC
const onePc: Node[] = [
  { name: "Your window", about: "the one you pick" },
  { name: "DeskCam", about: "fits it to the frame" },
  { name: "Camera", about: "named DeskCam", hot: true },
  { name: "Your call app", about: "shows it to the others" },
];
const onePcWide = picture(880, 124,
  ...onePc.map((n, i) => stop(2 + i * 228, 22, 192, 80, n)),
  ...[0, 1, 2].map((i) => arrow(200 + i * 228, 62, 224 + i * 228, 62)));
const onePcNarrow = picture(320, 376,
  ...onePc.map((n, i) => stop(30, 8 + i * 98, 260, 66, n)),
  ...[0, 1, 2].map((i) => arrow(160, 79 + i * 98, 160, 101 + i * 98)));

// How the picture travels, from one computer to another that is a camera: one with Windows or Linux
const mac: Node[] = [
  { name: "Your window", about: "the one you pick" },
  { name: "DeskCam", about: "sends the picture" },
];
const pc: Node[] = [
  { name: "DeskCam", about: "receives it" },
  { name: "Camera", about: "named DeskCam", hot: true },
  { name: "Your call app", about: "shows it" },
];
const macToPcWide = picture(880, 156,
  group(0, 4, 316, 148, "The computer that sends"),
  ...mac.map((n, i) => stop(14 + i * 156, 50, 132, 84, n)),
  arrow(149, 92, 167, 92),
  text(361, 60, "Private", { size: 15, weight: 700, at: "middle" }),
  text(361, 78, "network", { size: 15, weight: 700, at: "middle" }),
  arrow(322, 92, 400, 92),
  text(361, 114, "encrypted", { size: 14, fill: "quiet", at: "middle" }),
  group(406, 4, 474, 148, "The computer that receives"),
  ...pc.map((n, i) => stop(420 + i * 157, 50, 132, 84, n)),
  arrow(555, 92, 574, 92),
  arrow(712, 92, 731, 92));
const macToPcNarrow = picture(320, 568,
  group(0, 0, 320, 212, "The computer that sends"),
  ...mac.map((n, i) => stop(30, 42 + i * 88, 260, 64, n)),
  arrow(160, 109, 160, 127),
  arrow(160, 218, 160, 262),
  text(174, 236, "Private network", { size: 15, weight: 700 }),
  text(174, 254, "encrypted", { size: 14, fill: "quiet" }),
  group(0, 268, 320, 300, "The computer that receives"),
  ...pc.map((n, i) => stop(30, 310 + i * 88, 260, 64, n)),
  arrow(160, 377, 160, 395),
  arrow(160, 465, 160, 483));

// How the Windows code is laid out
const decode: Node = { name: "Capture, or decode", about: "whichever it is" };
const scale: Node = { name: "Scale", about: "black bars, NV12" };
const codeWide = picture(880, 306,
  stop(2, 48, 178, 58, { name: "Window, monitor", about: "or a camera of this PC" }),
  stop(2, 116, 178, 58, { name: "H.264 pictures", about: "from another computer" }),
  path("M186 77H204V145H186", "link", 2.25),
  arrow(204, 111, 224, 111),
  group(228, 4, 652, 176, "DeskCam.exe, in your session"),
  stop(246, 70, 188, 82, decode),
  arrow(440, 111, 462, 111),
  stop(468, 70, 180, 82, scale),
  arrow(654, 111, 676, 111),
  stop(682, 70, 180, 82, { name: "Shared memory", about: "the newest picture" }),
  group(560, 192, 320, 112, "deskcam_source.dll"),
  arrow(772, 158, 772, 226),
  stop(682, 232, 180, 58, { name: "Hands it out", about: "30 a second" }),
  text(576, 262, "in the Windows", { size: 14, fill: "quiet" }),
  text(576, 280, "camera service", { size: 14, fill: "quiet" }),
  arrow(554, 261, 510, 261),
  stop(300, 232, 204, 58, { name: "Windows virtual camera", about: "named DeskCam", hot: true }),
  arrow(294, 261, 250, 261),
  stop(84, 232, 160, 58, { name: "Call apps", about: "open the camera" }));
const codeNarrow = picture(320, 720,
  stop(2, 2, 152, 60, { name: "Window, monitor", about: "or a camera" }),
  stop(166, 2, 152, 60, { name: "H.264 pictures", about: "from another computer" }),
  arrow(78, 68, 78, 90),
  arrow(242, 68, 242, 90),
  group(0, 96, 320, 296, "DeskCam.exe, in your session"),
  stop(30, 138, 260, 62, decode),
  arrow(160, 205, 160, 221),
  stop(30, 226, 260, 62, scale),
  arrow(160, 293, 160, 309),
  stop(30, 314, 260, 62, { name: "Shared memory", about: "the newest picture" }),
  arrow(160, 398, 160, 420),
  group(0, 426, 320, 118, "deskcam_source.dll"),
  stop(30, 468, 260, 62, { name: "Hands it out, 30 a second", about: "in the Windows camera service" }),
  arrow(160, 550, 160, 568),
  stop(30, 574, 260, 60, { name: "Windows virtual camera", about: "named DeskCam", hot: true }),
  arrow(160, 639, 160, 655),
  stop(30, 660, 260, 58, { name: "Call apps", about: "open the camera" }));

// The feed protocol, in order: docs/protocol.md, section 4
const messages: { words: string; about: string; from: "sender" | "receiver" | "both" }[] = [
  { words: "HELLO", about: "after both checked who it is", from: "sender" },
  { words: "WAIT", about: "only for a new machine", from: "receiver" },
  { words: "WELCOME", about: "the sender is let in", from: "receiver" },
  { words: "CAMERA", about: "the size, and if it is in use", from: "receiver" },
  { words: "FRAME", about: "H.264, while it is in use", from: "sender" },
  { words: "KEY", about: "when it needs a key frame", from: "receiver" },
  { words: "PING", about: "after 2 seconds of silence", from: "both" },
  { words: "CLOSE", about: "with a reason", from: "both" },
];
const end = 60 + messages.length * 58;
const protocol = picture(360, end + 4,
  path(`M46 40V${end}M314 40V${end}`, "rule", 2),
  box(2, 4, 88, 36, "well", 10),
  text(46, 27, "Sender", { weight: 700, at: "middle", size: 15 }),
  box(270, 4, 88, 36, "well", 10),
  text(314, 27, "Receiver", { weight: 700, at: "middle", size: 15 }),
  ...messages.flatMap(({ words, about, from }, i) => {
    const y = 82 + i * 58;
    const line = from === "receiver" ? arrow(306, y, 54, y) : arrow(54, y, 306, y, { both: from === "both" });
    return [text(180, y - 9, words, { weight: 700, size: 15, at: "middle" }), line, text(180, y + 18, about, { size: 14, fill: "quiet", at: "middle" })];
  }));

// The menus. The words are those in src/app/main.cpp, mac/Sources/DeskCamApp and linux/src/menu.cpp.
type Item = { words: string; grey?: boolean; tick?: boolean; more?: boolean; bold?: boolean } | "line";
function menu(x: number, y: number, w: number, items: Item[]) {
  const parts: string[] = [];
  const middles: number[] = [];
  let at = y + 10;
  for (const item of items) {
    if (item === "line") {
      parts.push(path(`M${x + 12} ${at + 6}H${x + w - 12}`, "rule", 1.5));
      middles.push(at + 6);
      at += 13;
      continue;
    }
    parts.push(text(x + 38, at + 21, item.words, { fill: item.grey ? "quiet" : "ink", weight: item.bold ? 700 : 400 }));
    if (item.tick) parts.push(path(`M${x + 15} ${at + 16}l4 5l8 -10`, "link", 2.5));
    if (item.more) parts.push(path(`M${x + w - 20} ${at + 10}l5 5l-5 5`, "ink", 2));
    middles.push(at + 15);
    at += 32;
  }
  const h = at + 10 - y;
  return { svg: [box(x, y, w, h, "glass-solid", 12, "rule"), ...parts].join("\n"), h, middles };
}

const pcItems: Item[] = [
  { words: "Your window", grey: true },
  "line",
  { words: "Choose source...", bold: true },
  { words: "Stop camera" },
  { words: "Resolution", more: true },
  { words: "Hide title bar", tick: true },
  "line",
  { words: "Send to", more: true },
  { words: "Receive from my machines" },
  { words: "Allowed machines", more: true },
  "line",
  { words: "About DeskCam" },
  { words: "Quit" },
];
const macItems: Item[] = [
  { words: "Your window", grey: true },
  "line",
  { words: "Choose window or monitor..." },
  { words: "Choose camera", more: true },
  { words: "Show preview" },
  { words: "Stop" },
  "line",
  { words: "Send to", more: true },
  "line",
  { words: "Receive from my machines" },
  { words: "Allowed machines", more: true },
  "line",
  { words: "Hide title bar", tick: true },
  { words: "1280 x 720", tick: true },
  { words: "1920 x 1080" },
  "line",
  { words: "About DeskCam" },
  { words: "Quit DeskCam" },
];
// On X11. On Wayland, "Hide title bar" is grey.
const linuxItems: Item[] = [
  { words: "Showing a window", grey: true },
  "line",
  { words: "Choose window or monitor..." },
  { words: "Choose camera", more: true },
  { words: "Show preview" },
  { words: "Stop camera" },
  { words: "Resolution", more: true },
  { words: "Hide title bar", tick: true },
  "line",
  { words: "Send to", more: true },
  { words: "Receive from my machines" },
  { words: "Allowed machines", more: true },
  "line",
  { words: "About DeskCam" },
  { words: "Quit" },
];
/** The menu with what opens beside some of its lines, and the menu by itself. */
function menus(items: Item[], beside: { line: number; items: Item[]; up?: number }[]) {
  const main = menu(2, 2, 296, items);
  const more = beside.map((b) => {
    const y = main.middles[b.line];
    return `${menu(330, y - 25 - (b.up ?? 0), 262, b.items).svg}\n${path(`M304 ${y}H324`, "link", 2.25)}`;
  });
  return [picture(594, main.h + 4, main.svg, ...more), picture(300, main.h + 4, main.svg)];
}
const [menuPc, menuPcNarrow] = menus(pcItems, [
  { line: 4, up: 32, items: [{ words: "1280 x 720", tick: true }, { words: "1920 x 1080" }] },
  { line: 7, items: [{ words: "my-mac" }] },
  { line: 9, items: [{ words: "Remove my-mac" }] },
]);
const [menuMac, menuMacNarrow] = menus(macItems, [
  { line: 3, items: [{ words: "Built-in camera" }, { words: "My other camera" }] },
  { line: 7, items: [{ words: "my-pc" }, { words: "my-laptop (offline)", grey: true }] },
  { line: 10, up: -14, items: [{ words: "Remove my-pc" }] },
]);
const [menuLinux, menuLinuxNarrow] = menus(linuxItems, [
  { line: 3, up: 32, items: [{ words: "Built-in camera" }, { words: "My other camera" }] },
  { line: 6, up: 24, items: [{ words: "1280 x 720", tick: true }, { words: "1920 x 1080" }] },
  { line: 9, up: 10, items: [{ words: "my-pc" }, { words: "my-mac (offline)", grey: true }] },
  { line: 11, up: -14, items: [{ words: "Remove my-pc" }] },
]);

// The three steps of the product page. The words beside them say it all, so these have hardly any.
const bar = (x: number, y: number, w: number, fill = "rule") => box(x, y, w, 7, fill, 3.5);
const pick = picture(280, 150,
  box(2, 2, 276, 146, "glass-solid", 14, "rule"),
  bar(20, 24, 84),
  bar(20, 48, 66),
  box(12, 68, 112, 30, "orange", 8),
  bar(20, 80, 60, "on-orange"),
  bar(20, 112, 90),
  bar(20, 130, 58),
  box(138, 18, 124, 114, "well", 10),
  box(210, 18, 52, 34, "yellow", 1),
  dot(180, 86, 19, "teal"),
  dot(210, 94, 25, "orange"),
  // The pointer
  `<path d="M100 84v25l6 -5l4 10l5 -2l-4 -10h8z" style="fill:var(--ink);stroke:var(--glass-solid);stroke-width:2;stroke-linejoin:round"/>`);
const choose = picture(280, 150,
  box(2, 2, 276, 146, "glass-solid", 14, "rule"),
  text(20, 33, "Camera", { size: 15, fill: "quiet" }),
  box(12, 48, 256, 42, "orange", 10),
  path("M25 69l5 6l10 -12", "on-orange", 2.75),
  text(52, 75, "DeskCam", { size: 17, weight: 700, fill: "on-orange" }),
  bar(52, 107, 116),
  bar(52, 129, 82));
const change = picture(280, 150,
  box(2, 8, 104, 60, "glass-solid", 10, "rule"),
  bar(12, 19, 44),
  dot(54, 47, 13, "teal"),
  box(2, 82, 104, 60, "glass-solid", 10, "orange"),
  bar(12, 93, 44),
  dot(54, 121, 13, "orange"),
  path("M112 38H122Q134 38 134 50V62", "rule", 2.25),
  path("M112 112H122Q134 112 134 100V75", "link", 2.25),
  arrow(134, 75, 158, 75),
  // The camera, with the second window in its picture
  box(166, 27, 112, 84, "glass-solid", 14, "ink"),
  dot(222, 69, 31, "well"),
  dot(222, 69, 20, "orange"),
  path("M200 124H244", "ink", 4));

export const diagrams: Record<string, string> = {
  "one-pc": onePcWide,
  "one-pc-narrow": onePcNarrow,
  "mac-to-pc": macToPcWide,
  "mac-to-pc-narrow": macToPcNarrow,
  code: codeWide,
  "code-narrow": codeNarrow,
  protocol,
  "menu-pc": menuPc,
  "menu-pc-narrow": menuPcNarrow,
  "menu-mac": menuMac,
  "menu-mac-narrow": menuMacNarrow,
  "menu-linux": menuLinux,
  "menu-linux-narrow": menuLinuxNarrow,
  "step-pick": pick,
  "step-choose": choose,
  "step-change": change,
};
