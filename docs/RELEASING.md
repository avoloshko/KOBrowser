# Releasing

Releases are built and published by GitHub Actions only
([`release.yml`](../.github/workflows/release.yml)), from the tagged source.
Nobody uploads binaries by hand: the workflow attaches the zips itself, with a
signed build provenance attestation, so anyone can check that a download was
built by this repository's workflow from that exact commit:

```sh
gh attestation verify kobrowser-kobo-<version>.zip -R <owner>/kobrowser
```

A build takes about 11-13 hours, as a chain of free runner jobs that each
continue from the previous one's build state.

## Steps

1. Update [`VERSION`](../VERSION) and add a section to
   [`CHANGELOG.md`](../CHANGELOG.md). Commit and push.
2. Optional, recommended: a test build. Actions → **Release build** → Run
   workflow. When it is done, download the run's `kobrowser-dist` artifact and
   try both zips on devices:
   * KOReader → Tools → KOBrowser on both;
   * NickelMenu on a Kobo, the Apps tab or KUAL on a Kindle;
   * typing in the address box and in a page;
   * the menu pages (settings, bookmarks, history);
   * exit returning to where you started.
3. Tag the commit and push the tag:

   ```sh
   git tag -a "v$(cat VERSION)" -m "v$(cat VERSION)"
   git push origin "v$(cat VERSION)"
   ```

   This starts **Release build** again, for the tag. At the end it publishes
   the GitHub release **KOBrowser \<version\>**: install instructions and the
   changelog section as notes ([`.github/release-notes.md`](../.github/release-notes.md)
   + `CHANGELOG.md`), `kobrowser-kobo-<version>.zip`,
   `kobrowser-kindle-<version>.zip` and `SHA256SUMS` attached, and their
   attestations. The tag must match `VERSION`.

If a release for the tag already exists (e.g. created on the website), the
workflow replaces its files and notes and publishes it.

Each zip is about 95 MB, well under GitHub's 2 GB limit per release file.

Local builds (`build/build.sh`, see [BUILDING.md](BUILDING.md)) are for
development; their zips are not for publishing.
