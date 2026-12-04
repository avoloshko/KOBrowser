A web browser for jailbroken Kindle and Kobo e-readers: Chromium drawn straight
to the e-ink screen, with touch, an on-screen keyboard and a KOReader plugin.

## Install
1. Download the zip for your device: **kobrowser-kobo-{VERSION}.zip** or
   **kobrowser-kindle-{VERSION}.zip**.
2. Connect the e-reader over USB and unzip it into the root of its drive,
   merging folders.
3. Eject, then start it:
   * **KOReader** (both): restart KOReader once, then Tools → KOBrowser
   * **Kobo**: NickelMenu → KOBrowser
   * **Kindle**: KPP Mods Apps tab or library shortcut, or KUAL → KOBrowser

See the [README](https://github.com/{REPO}#readme) for requirements and details.

## Built by GitHub Actions
These zips were built and attached by this repository's
[release workflow](https://github.com/{REPO}/actions/workflows/release.yml)
from the tagged source; nothing was uploaded by hand. To verify a download:

```sh
gh attestation verify kobrowser-kobo-{VERSION}.zip -R {REPO}
sha256sum -c SHA256SUMS
```
