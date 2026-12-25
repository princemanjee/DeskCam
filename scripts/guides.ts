// Turns docs/guides/*.md into pages with the head, top bar and foot of site/index.html, and checks every
// link inside the built site. The guides have one text: the Markdown. Used by scripts/pages.ts.
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { basename, dirname, join, posix, relative } from "node:path";

const source = "https://github.com/princemanjee/DeskCam";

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
    const html = Bun.markdown
      .html(markdown, { headings: { ids: true } })
      .replace(/<p>(?=[^\n]*<strong>)(?:(?:<a href="[\w-]+\.md">[^<]*<\/a>|<strong>[^<]*<\/strong>)(?: \| )?){4}<\/p>\n/, "")
      .replace(/<ul>\n(?:<li><a href="#[^"]*">[^\n]*<\/a><\/li>\n)+<\/ul>\n/, "");
    const article = new HTMLRewriter()
      .on("a[href]", { element: (a) => void a.setAttribute("href", follow(a.getAttribute("href")!, root, from, problems)) })
      .on("img[src]", {
        element(img) {
          const src = img.getAttribute("src")!;
          const file = join(root, "docs", "guides", src);
          if (isOutside(src) || !existsSync(file)) return void problems.push(`${from}: the picture ${src} is not in the repository`);
          mkdirSync(join(out, "img", "guides"), { recursive: true });
          copyFileSync(file, join(out, "img", "guides", basename(file)));
          img.setAttribute("src", `img/guides/${basename(file)}`);
          img.setAttribute("loading", "lazy");
        },
      })
      // A wide table or a long command scrolls by itself, also with the keyboard.
      .on("table", {
        element(table) {
          table.before('<div class="scroll" tabindex="0" role="region" aria-label="Table">', { html: true });
          table.after("</div>", { html: true });
        },
      })
      .on("pre", { element: (pre) => void pre.setAttribute("tabindex", "0") })
      .transform(html);

    const title = plain(html.match(/<h1[^>]*>([\s\S]*?)<\/h1>/)?.[1] ?? guide.name);
    const about = plain(html.match(/<p>([\s\S]*?)<\/p>/)?.[1] ?? "").replace(/\s+/g, " ");
    const inside = [...html.matchAll(/<h2 id="([^"]+)"[^>]*>([\s\S]*?)<\/h2>/g)]
      .map(([, id, text]) => `<li><a href="#${id}">${plain(text)}</a></li>`)
      .join("\n");
    const before = guides[i - 1];
    const after = guides[i + 1];
    const top = part(index, "top").replace(`<a href="${guide.file}.html">`, `<a href="${guide.file}.html" aria-current="page">`);

    writeFileSync(
      join(out, `${guide.file}.html`),
      `<!doctype html>
<html lang="en">
<head>
${part(index, "head")}<title>${title.includes("DeskCam") ? title : `${title} - DeskCam`}</title>
<meta name="description" content="${attribute(about)}">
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
      // Nothing is loaded from elsewhere: no trackers, outside scripts or fonts.
      if (loads && !link.startsWith("data:")) problems.push(`${from} loads ${link} from outside the site`);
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
    } else if (file.endsWith(".css")) {
      for (const [, link] of readFileSync(join(out, file), "utf8").matchAll(/(?:url\(|@import\s+)["']?([^"')]+)/g)) look(file, link, true);
    }
  }
  return problems;
}
