# Making a release

Everything is built on your own computers and uploaded by hand. One command makes the download for the system it runs on:

```
bun run release
```

It needs the same tools as `bun run build`. It takes the current commit, not the files as they are in your folder, so commit first. Then it:

1. makes a clean checkout of that commit in a temporary folder
2. runs `bun run check` there
3. packs the zip, unpacks it again and looks at what is in it: the right files, the right version, and no path of your computer in the programs
4. writes the zip and its `.sha256` to `build/release`

It publishes nothing, and a DeskCam that is running is left alone.

The download for Linux is made on the Mac, in containers: `bun run release --linux`. It runs `bun run linux:check` and `bun run linux:package` in the clean checkout, and needs [Docker](https://www.docker.com). No release has one yet, and no real Linux computer has run it. When one is added, change the pages that say that there is no download: `scripts/systems.test.ts` names them.

| | Windows | Mac | Linux |
| --- | --- | --- | --- |
| File | `DeskCam-VERSION-windows-x64.zip` | `DeskCam-VERSION-mac-arm64.zip` | `DeskCam-VERSION-linux-x64.deb` |
| In it | `DeskCam.exe`, `deskcam_source.dll`, `LICENSE.txt`, `Read me.txt` | `DeskCam.app`, with the licence in `Contents/Resources` | The files that [the package](linux-spec.md#package) installs |
| Signature | None | Ad hoc, not notarised | None |

A second run from the same commit makes the same app but not the same zip, so its SHA-256 is another one. Always upload a zip together with the `.sha256` from the same run.

## The version

It is written once, as `version` in `package.json`. The About dialogs, the details of `DeskCam.exe`, `Info.plist` and the names of the files take it from there. The notes for it are in `docs/releases/VERSION.md`; without that file `bun run release` stops.

## Steps

**Before**

- [ ] Set the version in `package.json` and write its notes, with the known limits. Compare them with [unfinished.md](unfinished.md).
- [ ] Update the name of the notes in the README.
- [ ] Everything is merged into `main` and pushed. Both computers are on that same commit.
- [ ] `bun run e2e` passes on both.

**Make and try**

- [ ] `bun run release` on the PC and on the Mac, and `bun run release --linux` on the Mac if this release has Linux. All name the same commit at the end.
- [ ] Copy the Mac's two files into `build/release` on the PC.
- [ ] Both hashes match: `Get-FileHash` in PowerShell, or `shasum -a 256 -c NAME.zip.sha256`.
- [ ] Unpack each zip in an empty folder and start what is in it. On Windows with `DeskCam.exe --test-copy`, beside the DeskCam you use.

**Publish,** only when the owner says so:

- [ ] Make a draft, which nobody else sees. In PowerShell, in the root of the repository:

  ```powershell
  gh release create vVERSION --draft --prerelease --target COMMIT --title "DeskCam VERSION" --notes-file docs/releases/VERSION.md (Get-ChildItem build/release/DeskCam-VERSION-*).FullName
  ```

- [ ] Look at the draft: four files, and the notes.
- [ ] `gh release edit vVERSION --draft=false`
- [ ] Download both zips from the page in a browser, compare the hashes and follow the [Install guide](guides/install.md) as a stranger would, with the warnings.

**Take it back** when something is badly wrong: `gh release edit vVERSION --draft=true` hides it again. Then fix it under a new version. Never put another file under a version that people may already have.
