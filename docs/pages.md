# The product page

DeskCam's public site is at <https://cv.princerehman.com/DeskCam/>: the product page and the four guides. This file says how it is made and published.

```
bun run site:build             # site/ and docs/guides/ -> build/site/
bun run site:serve             # the same, then http://localhost:4173/DeskCam/
bun run site:publish           # lists the files and sends nothing
bun run site:publish --yes     # pushes them to the gh-pages branch of origin
bun run site:art               # makes the pictures and diagrams again; only after a change to them
```

Publishing does not turn Pages on and does not change who can see the repository. Both are settings of the repository.

## What is where

| File | What it is |
| --- | --- |
| `site/index.html` | The product page. The parts between `<!--head-->`, `<!--top-->` and `<!--foot-->` marks are also used for the guides. |
| `site/style.css` | The design, and the colours of every mode |
| `site/mode.js` | The mode switch |
| `images` | The artwork as it was made, 2688 x 1512 |
| `site/img` | The small versions of the artwork; real frames of a test window from the Mac app, and its preview window. Never the desktop of anybody. |
| `site/img/diagrams` | The diagrams, drawn by `scripts/diagrams.ts`. Change them there, not here. |
| `site/fonts` | The fonts and their licences. All three have the SIL Open Font License. |
| `docs/guides/*.md` | The only text of the guides. `scripts/guides.ts` makes a page of each. |

## Rules

- What the page says stays within [verification.md](verification.md) and the files that it lists.
- It names no other product, except what a reader must install or run. The same goes for the README and everything in `docs/`. `bun run check` looks for the names listed in `scripts/names.test.ts`.
- One thing is loaded from another site: the tag that counts visits, on every page. No other scripts, and no fonts. The build fails if something else is.
- Links inside the site are relative, because the site is under `/DeskCam/`. The build fails on a link that starts with `/`, leads nowhere, or names a heading that is not there.
- In a guide, link to another guide or a file of the repository by its path, as for reading it in the repository. The build turns the first into a link to that page, and the second into a link to the file on `main`.
- A guide's own row of links to the guides and its list of headings are left out of its page, which has both already.

## Pictures and diagrams

- **Artwork is never shown as a screenshot.** Its alt text begins with "Artwork", or is empty where the words beside it say the same. Real frames are called real frames, and a drawing of a menu is called a drawing.
- **What must be exact is a diagram,** not artwork: the way of the picture, the steps, the menus, the protocol. The words in a drawn menu are those of the app. When a menu or the protocol changes, change `scripts/diagrams.ts` and run `bun run site:art`.
- In the page and the guides a diagram is a normal picture, `img/diagrams/NAME.svg`. The build puts the drawing itself in the page, so that it follows the mode. When there is a `NAME-narrow.svg`, a phone gets that one.
- Every picture has its width and height and an alt text, so nothing jumps while the page loads. The build fails without them. In a guide the build adds the size.
- The top of the page has two pictures, `hero-light` and `hero-dark`. The browser loads only the one for the mode it shows.
- `site/img/*.webp` of the artwork come from `images` with `cwebp`, by `scripts/art.ts`, which holds the crops. The real frames are WebP without loss.

**The picture for shared links,** `site/img/share.jpg`, is a screenshot of `scripts/share.html` at exactly 1200 x 630, as JPEG at quality 86. Open that file in a browser, set the size in its developer tools, take the screenshot and put it in place of the old one.

## Modes

Light, Dark, Hybrid and System. System follows the computer and is the default, also without JavaScript. The choice is kept in the reader's browser under `deskcam-mode` and sent nowhere.

Every colour in `style.css` is a pair, `light-dark(light, dark)`, and a mode only sets which of the two is used. Hybrid is the dark page with `.glass` set to light.

Text on glass must keep a contrast of 4.5 to 1 in each mode, over the shapes too. So the coloured shapes stay behind panels, and no text without a panel may run over them. When you move a shape or change a colour, look at all modes, wide and on a phone.

## Where it is hosted

The host of the repository also serves the site, from the `gh-pages` branch. It calls this Pages.

- A Pages site can be read by anyone on the internet, also when its repository is private. ([Creating a site](https://docs.github.com/en/pages/getting-started-with-github-pages/creating-a-github-pages-site))
- On the free plan the repository must be public to have one.
- This repository has no workflow of its own, but the host deploys every Pages site with an automatic run of its own, also when the source is a branch. ([Configuring a publishing source](https://docs.github.com/en/pages/getting-started-with-github-pages/configuring-a-publishing-source-for-your-github-pages-site))
