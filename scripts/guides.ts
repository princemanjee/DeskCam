// Turns docs/guides/*.md into pages with the head, top bar and foot of site/index.html, and checks every
// link inside the built site. The guides have one text: the Markdown. Used by scripts/pages.ts.
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { basename, dirname, join, posix, relative } from "node:path";

const source = "https://github.com/princemanjee/DeskCam";

/** The Google tag that all of the owner's sites carry. The one thing the pages load from elsewhere. */
export const googleTag = "https://www.googletagmanager.com/gtm.js?id=GTM-PP83SZB6";

/** The guides, in the order a reader needs them. The top bar of site/index.html names the same four. */
export const guides = [
  { file: "quick-start", name: "Quick Start" },
  { file: "install", name: "Install" },
  { file: "user-guide", name: "User Guide" },
  { file: "developer-guide", name: "Developer Guide" },
];

/** A part of site/index.html, between <!--name--> and <!--/name-->. */
function part(page: string, name: string): string {
  const found = page.match(new RegExp(`<!--${name}\\b[^>]*-->\\n([\\s\\S]*?)<!--/${name}-->`));
  if (!found) throw new Error(`site/index.html has no <!--${name}--> part`);
  return found[1];
}

const isOutside = (link: string) => /^([a-z][a-z0-9+.-]*:|\/\/)/i.test(link);
const plain = (html: string) => html.replace(/<[^>]*>/g, "").trim();
const attribute = (text: string) => text.replace(/&(?!#?\w+;)/g, "&amp;").replaceAll('"', "&quot;");

/** Where a link of a guide leads on the site: another guide's page, or the file in the repository. */
function follow(link: string, root: string, from: string, problems: string[]): string {
  if (isOutside(link) || link.startsWith("#")) return link;
  const [path, hash] = link.split("#");
  const target = posix.normalize(posix.join("docs/guides", decodeURI(path)));
  const guide = guides.find((g) => target === `docs/guides/${g.file}.md`);
  const anchor = hash ? `#${hash}` : "";
  if (guide) return `${guide.file}.html${anchor}`;
  if (target.startsWith("..") || !existsSync(join(root, target))) {
    problems.push(`${from}: ${link} leads to no file`);
    return link;
  }
  return `${source}/${statSync(join(root, target)).isDirectory() ? "tree" : "blob"}/main/${target}${anchor}`;
}

/** Width and height of a WebP, PNG or SVG file. With them on the <img>, the page keeps its place while it loads. */
export function sizeOf(file: string): { width: number; height: number } {
  const b = readFileSync(file);
  if (b.toString("latin1", 1, 4) === "PNG") return { width: b.readUInt32BE(16), height: b.readUInt32BE(20) };
  if (b.toString("latin1", 8, 12) === "WEBP") {
    const kind = b.toString("latin1", 12, 16);
    if (kind === "VP8 ") return { width: b.readUInt16LE(26) & 0x3fff, height: b.readUInt16LE(28) & 0x3fff };
    if (kind === "VP8L") return { width: (b.readUInt32LE(21) & 0x3fff) + 1, height: ((b.readUInt32LE(21) >>> 14) & 0x3fff) + 1 };
    if (kind === "VP8X") return { width: b.readUIntLE(24, 3) + 1, height: b.readUIntLE(27, 3) + 1 };
  }
  const svg = b.toString("utf8").match(/<svg\b[^>]*\swidth="(\d+)" height="(\d+)"/);
  if (svg) return { width: Number(svg[1]), height: Number(svg[2]) };
  throw new Error(`${file}: this kind of picture has no known size`);
}

/**
 * Puts the drawing in place of each <img src="img/diagrams/NAME.svg">, so that it takes the mode, colours and fonts
 * of the page. When there is a NAME-narrow.svg too, style.css shows the one that fits. The alt text stays the text
 * for screen readers; an empty one hides the drawing from them.
 */
export function inlineDiagrams(html: string, root: string): string {
  return html.replace(/<img\b[^>]*\ssrc="img\/diagrams\/([\w-]+)\.svg"[^>]*>/g, (img, name) => {
    const file = (n: string) => join(root, "site", "img", "diagrams", `${n}.svg`);
    if (!existsSync(file(name))) return img; // checkLinks names it
    const draw = (n: string, kind: string) =>
      readFileSync(file(n), "utf8")
        .replace(/<style>[\s\S]*?<\/style>\n/, "")
        .replace(/<svg xmlns="[^"]*"/, `<svg class="${kind}" style="--full:${sizeOf(file(n)).width}px" aria-hidden="true"`)
        .trim();
    const narrow = existsSync(file(`${name}-narrow`));
    const alt = img.match(/\salt="([^"]*)"/)?.[1];
    const label = alt ? `role="img" aria-label="${alt}"` : 'aria-hidden="true"';
    const drawings = narrow ? `${draw(name, "roomy")}${draw(`${name}-narrow`, "narrow")}` : draw(name, "always");
    return `<span class="diagram" ${label}>${drawings}</span>`;
  });
}

/** Lets a long path or command go on in the next line after a slash. style.css never breaks a name itself. */
export function breakable(html: string): string {
  return html.replace(/<pre\b[\s\S]*?<\/pre>|<code>([^<]*)<\/code>/g, (all, code?: string) =>
    code === undefined ? all : `<code>${code.replace(/[\\/](?=[^\\/])/g, "$&<wbr>")}</code>`);
}

/**
 * Gives each cell the head of its column. In a narrow box style.css shows a row as a block with these words beside the
 * values, so that no column is off the screen. The roles keep it a table for screen readers, whatever its display is.
 */
export function stackable(html: string): string {
  return html.replace(/<table>([\s\S]*?)<\/table>/g, (_, inner: string) => {
    const heads = [...inner.matchAll(/<th\b[^>]*>([\s\S]*?)<\/th>/g)].map(([, head]) => plain(head));
    const rows = inner
      .replace(/<(thead|tbody)>/g, '<$1 role="rowgroup">')
      .replace(/<th\b/g, '<th role="columnheader"')
      .replace(/<tr>([\s\S]*?)<\/tr>/g, (_, cells: string) => {
        let column = 0;
        return `<tr role="row">${cells.replace(/<td\b/g, () => `<td role="cell" data-head="${attribute(heads[column++] ?? "")}"`)}</tr>`;
      });
    return `<table role="table" class="${heads.length > 3 ? "many" : "few"}">${rows}</table>`;
  });
}

export function buildGuides(root: string, out: string): string[] {
  const problems: string[] = [];
  const index = readFileSync(join(root, "site", "index.html"), "utf8");
  if (!Bun.markdown) throw new Error("Building the guides needs Bun 1.3.8 or later.");

  for (const [i, guide] of guides.entries()) {
    const from = `docs/guides/${guide.file}.md`;
    if (!existsSync(join(root, from))) {
      problems.push(`${from} is missing, and the page links to it`);
      continue;
    }
    const markdown = readFileSync(join(root, from), "utf8");
    // The pages have a top bar and "On this page", so the Markdown's own row of guides and list of headings go.
    const html = breakable(stackable(Bun.markdown.html(markdown, { headings: { ids: true } })))
      .replace(/<p>(?=[^\n]*<strong>)(?:(?:<a href="[\w-]+\.md">[^<]*<\/a>|<strong>[^<]*<\/strong>)(?: \| )?){4}<\/p>\n/, "")
      .replace(/<ul>\n(?:<li><a href="#[^"]*">[^\n]*<\/a><\/li>\n)+<\/ul>\n/, "");
    const article = new HTMLRewriter()
      .on("a[href]", { element: (a) => void a.setAttribute("href", follow(a.getAttribute("href")!, root, from, problems)) })
      .on("img[src]", {
        element(img) {
          const src = img.getAttribute("src")!;
          const file = join(root, "docs", "guides", src);
          if (isOutside(src) || !existsSync(file)) return void problems.push(`${from}: the picture ${src} is not in the repository`);
          // A picture of the site is there already.
          const inSite = relative(join(root, "site"), file).replaceAll("\\", "/");
          if (inSite.startsWith("..")) {
            mkdirSync(join(out, "img", "guides"), { recursive: true });
            copyFileSync(file, join(out, "img", "guides", basename(file)));
            img.setAttribute("src", `img/guides/${basename(file)}`);
          } else {
            img.setAttribute("src", inSite);
          }
          const size = sizeOf(file);
          img.setAttribute("width", String(size.width));
          img.setAttribute("height", String(size.height));
          // The one at the top is seen at once.
          if (basename(file) !== `guide-${guide.file}.webp`) img.setAttribute("loading", "lazy");
        },
      })
      // style.css makes a table fit its box. Should one not fit, or a command be long, it scrolls, also with the keyboard.
      .on("table", {
        element(table) {
          table.before('<div class="scroll" tabindex="0" role="region" aria-label="Table">', { html: true });
          table.after("</div>", { html: true });
        },
      })
      .on("pre", { element: (pre) => void pre.setAttribute("tabindex", "0") })
      .transform(html)
      // The guide's own picture goes beside its title and first words.
      .replace(/^(<h1[\s\S]*?<\/h1>)\n<p>(<img\b[^>]*img\/guide-[^>]*>)<\/p>\n(<p>[\s\S]*?<\/p>)/, '<header class="cover">\n<div>$1\n$3</div>\n$2\n</header>');

    const title = plain(html.match(/<h1[^>]*>([\s\S]*?)<\/h1>/)?.[1] ?? guide.name);
    const about = plain(html.match(/<p>(?!<img)([\s\S]*?)<\/p>/)?.[1] ?? "").replace(/\s+/g, " ");
    const inside = [...html.matchAll(/<h2 id="([^"]+)"[^>]*>([\s\S]*?)<\/h2>/g)]
      .map(([, id, text]) => `<li><a href="#${id}">${plain(text)}</a></li>`)
      .join("\n");
    const before = guides[i - 1];
    const after = guides[i + 1];
    const top = part(index, "top").replace(`<a href="${guide.file}.html">`, `<a href="${guide.file}.html" aria-current="page">`);

    writeFileSync(
      join(out, `${guide.file}.html`),
      inlineDiagrams(
        `<!doctype html>
<html lang="en">
<head>
${part(index, "head")}<title>${title.includes("DeskCam") ? title : `${title} - DeskCam`}</title>
<meta name="description" content="${attribute(about)}">
<meta property="og:title" content="DeskCam: ${attribute(title)}">
<meta property="og:description" content="${attribute(about)}">
<meta property="og:url" content="https://cv.princerehman.com/DeskCam/${guide.file}.html">
</head>
<body>
${top}
<div class="page"><div class="wrap">
<div class="stage guide">
<span class="shape yellow"></span><span class="shape round teal"></span><span class="shape round orange"></span>
<nav class="inside glass" aria-labelledby="inside">
<h2 id="inside">On this page</h2>
<ul>
${inside}
</ul>
</nav>
<main class="prose glass" id="main">
${article}<nav class="onward" aria-label="More guides">
${before ? `<a href="${before.file}.html">Back to ${before.name}</a>` : `<a href="./">Back to DeskCam</a>`}
${after ? `<a href="${after.file}.html">Next: ${after.name}</a>` : `<a href="${source}">See the source code</a>`}
</nav>
</main>
</div>
</div></div>
${part(index, "foot")}</body>
</html>
`,
        root,
      ),
    );
  }
  return problems;
}

/** Every link, picture, font and script inside the site must be there, under any path such as /DeskCam/. */
export function checkLinks(out: string): string[] {
  const problems: string[] = [];
  const files = readdirSync(out, { recursive: true, encoding: "utf8" });
  const ids = new Map<string, Set<string>>();
  for (const file of files.filter((f) => f.endsWith(".html"))) {
    const found = readFileSync(join(out, file), "utf8").matchAll(/\sid="([^"]+)"/g);
    ids.set(join(out, file), new Set([...found].map((m) => m[1])));
  }
  const look = (from: string, link: string, loads: boolean) => {
    if (isOutside(link)) {
      // Nothing but the Google tag is loaded from elsewhere: no other scripts, and no fonts.
      if (loads && link !== googleTag && !link.startsWith("data:")) problems.push(`${from} loads ${link} from outside the site`);
      return;
    }
    if (link.startsWith("/")) return void problems.push(`${from}: ${link} would leave /DeskCam/`);
    const [path, hash] = link.split("#");
    let target = path ? join(out, dirname(from), decodeURI(path)) : join(out, from);
    if (existsSync(target) && statSync(target).isDirectory()) target = join(target, "index.html");
    if (relative(out, target).startsWith("..") || !existsSync(target)) problems.push(`${from}: ${link} is not in the site`);
    else if (hash && !ids.get(target)?.has(decodeURIComponent(hash))) problems.push(`${from}: ${link} has no such heading`);
  };
  for (const file of files) {
    if (file.endsWith(".html")) {
      const text = readFileSync(join(out, file), "utf8");
      for (const [tag, name, , link] of text.matchAll(/<(\w+)\b[^>]*?\s(href|src)="([^"]*)"/g)) look(file, link, name !== "a");
      // The picture for shared links needs its whole address, but it is a file of the site.
      for (const [, link] of text.matchAll(/<meta property="og:image" content="https:\/\/cv\.princerehman\.com\/DeskCam\/([^"]*)"/g)) look(file, link, true);
      for (const [img] of text.matchAll(/<img\b[^>]*>/g)) {
        if (!/\swidth="\d+"/.test(img) || !/\sheight="\d+"/.test(img)) problems.push(`${file}: ${img} has no width and height, so the page would jump`);
        if (!/\salt="/.test(img)) problems.push(`${file}: ${img} has no alt text`);
      }
    } else if (file.endsWith(".css")) {
      for (const [, link] of readFileSync(join(out, file), "utf8").matchAll(/(?:url\(|@import\s+)["']?([^"')]+)/g)) look(file, link, true);
    }
  }
  return problems;
}
