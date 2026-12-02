# Releasing

Release zips are built either by GitHub Actions (`release.yml`, about 13-15
hours across a chain of free runner jobs, no machine of your own needed) or on
a developer machine with `build/build.sh` (a Linux host, or a Mac with
OrbStack: see [BUILDING.md](BUILDING.md)).

## With GitHub Actions

1. Update [`VERSION`](../VERSION) and add a section to
   [`CHANGELOG.md`](../CHANGELOG.md). Commit and push.
2. Tag and push the tag:

   ```sh
   git tag -a "v$(cat VERSION)" -m "v$(cat VERSION)"
   git push origin "v$(cat VERSION)"
   ```

   This starts **Release build**. When it is done, a draft release with the
   zips, `SHA256SUMS` and the changelog section as notes is waiting under
   Releases. (To build without a tag: Actions → Release build → Run workflow;
   the zips are then the run's `kobrowser-dist` artifact.)
3. Download the zips, test them on devices (step 3 below), then publish the
   draft.

## On your own machine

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
