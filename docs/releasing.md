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

The download for Linux is made on the Mac, in containers: `bun run release --linux`. It runs `bun run linux:check` and `bun run linux:package` in the clean checkout, and needs a program for Linux containers. No real Linux computer has run it.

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
- [ ] Everything is merged into `main` and pushed. The PC and the Mac, which also makes the file for Linux, are on that same commit.
- [ ] `bun run e2e` passes on both, and `bun run linux:e2e` on the Mac.

**Make and try**

- [ ] `bun run release` on the PC and on the Mac, and then for Linux `bun run release --linux` on the Mac. All three name the same commit at the end.
- [ ] Copy the Mac's four files into `build/release` on the PC.
- [ ] All hashes match: `Get-FileHash` in PowerShell, or `shasum -a 256 -c NAME.sha256`.
- [ ] Unpack each zip in an empty folder and start what is in it. On Windows with `DeskCam.exe --test-copy`, beside the DeskCam you use.
- [ ] Install the package, use it and remove it: `bun run linux:package --deb FILE --try as-downloaded` for its camera and `bun run linux:desktop --x64 --deb FILE` for its windows.
- [ ] Send between all three. On a PC that somebody is using, `build\deskcam_unseen.exe` does it without a window; its first lines say how.

**Publish,** only when the owner says so:

- [ ] Make a draft, which nobody else sees. In PowerShell, in the root of the repository:

  ```powershell
  gh release create vVERSION --draft --prerelease --target COMMIT --title "DeskCam VERSION" --notes-file docs/releases/VERSION.md (Get-ChildItem build/release/DeskCam-VERSION-*).FullName
  ```

- [ ] Look at the draft: six files, and the notes.
- [ ] `gh release edit vVERSION --draft=false`
- [ ] Only now, change the version in the download links and commands of the README, `site/index.html` and the guides, and publish [the page](pages.md). Before, the links would lead nowhere. `scripts/systems.test.ts` compares them with the files in the notes.
- [ ] Download all three files from the page in a browser, compare the hashes and follow the [Install guide](guides/install.md) as a stranger would, with the warnings.

**Take it back** when something is badly wrong: `gh release edit vVERSION --draft=true` hides it again. Then fix it under a new version. Never put another file under a version that people may already have.
