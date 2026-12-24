# GitHub Pages

The site is one page, `site/index.html`. Its claims stay within [verification.md](verification.md); its limits and setup steps also come from the [spec](spec.md) and the README.

```
bun run site:build             # site/ -> build/site/
bun run site:publish           # lists the files and sends nothing
bun run site:publish --yes     # pushes them to the gh-pages branch of origin
```

Publishing does not turn Pages on and does not change who can see the repository.

The scripts are not called `pages:...` on purpose: FleetCommand asks the owner to publish at each change of the docs when there is a `pages:publish` script, and this site stays private for now.

## Can this repository use Pages? (checked 2026-12-23)

**Not while it is private on its current plan.**

- The account is on GitHub Free: GitHub's API answers a request for branch protection on this repository with "Upgrade to GitHub Pro or make this repository public".
- "If the account that owns the repository uses GitHub Free or GitHub Free for organizations, the repository must be public." ([Creating a GitHub Pages site](https://docs.github.com/en/pages/getting-started-with-github-pages/creating-a-github-pages-site))
- GitHub Free includes Pages in public repositories only; GitHub Pro adds Pages in private ones. ([GitHub's plans](https://docs.github.com/en/get-started/learning-about-github/githubs-plans))

**Who could see the site:** anyone on the internet, with Pro too. "GitHub Pages sites are publicly available on the internet, even if the repository for the site is private." ([Creating a GitHub Pages site](https://docs.github.com/en/pages/getting-started-with-github-pages/creating-a-github-pages-site)) A site that only some people can read needs an organization on GitHub Enterprise Cloud. ([Changing the visibility of your site](https://docs.github.com/en/pages/getting-started-with-github-pages/changing-the-visibility-of-your-github-pages-site))

So the choices are: GitHub Pro (private code, public site), a public repository (public code and site), or no site for now.

## GitHub runs Actions for Pages

This repository has no workflow, but GitHub deploys every Pages site with an Actions run of its own, also when the source is a branch. ([Configuring a publishing source](https://docs.github.com/en/pages/getting-started-with-github-pages/configuring-a-publishing-source-for-your-github-pages-site)) For a private repository such runs can count against the plan's included Actions minutes.
