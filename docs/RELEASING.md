# Releasing

Release zips are built on a developer machine (a Linux host, or a Mac with
OrbStack: see [BUILDING.md](BUILDING.md)) and uploaded to GitHub by hand. A
full Chromium build doesn't fit in one free GitHub runner job (6-hour limit);
`.github/workflows/chromium-measure.yml` measures how far one gets.

1. Update [`VERSION`](../VERSION) and add a section to
   [`CHANGELOG.md`](../CHANGELOG.md).
2. Build and package:

   ```sh
   build/build.sh patch gen build package
   ```

   This writes `dist/kobrowser-kobo-<version>.zip`,
   `dist/kobrowser-kindle-<version>.zip` and `dist/SHA256SUMS`.
3. Install each zip on a device by unzipping it onto the USB drive, and test:
   * KOReader → Tools → KOBrowser on both;
   * NickelMenu on a Kobo, the Apps tab or KUAL on a Kindle;
   * typing in the address box and in a page;
   * the menu pages (settings, bookmarks, history);
   * exit returning to where you started.
4. Commit, tag and push:

   ```sh
   git commit -am "Release v$(cat VERSION)"
   git tag -a "v$(cat VERSION)" -m "v$(cat VERSION)"
   git push origin main --tags
   ```

5. Create the GitHub release with the zips and checksums, using that version's
   changelog section as the notes. With the GitHub CLI:

   ```sh
   v=$(cat VERSION)
   awk "/^## \\[$v\\]/{f=1;next} /^## \\[/{f=0} f" CHANGELOG.md > /tmp/notes.md
   gh release create "v$v" dist/kobrowser-*-"$v".zip dist/SHA256SUMS \
       --title "v$v" --notes-file /tmp/notes.md
   ```

   Or on github.com: Releases → Draft a new release → choose the tag, paste
   the notes, attach the three files.

Each zip is about 95 MB, well under GitHub's 2 GB limit per release file.
