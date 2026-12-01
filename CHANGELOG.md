# Changelog

## [0.1.0] - 2026-12-01

First release. Chromium 158.0.8127.88 for jailbroken Kindles and Kobos.

### Browser
* Draws directly to the e-ink framebuffer (custom Ozone platform, no X11).
* Toolbar like the Kindle's own browser: back, forward, address/search box,
  reload, menu, exit.
* Menu: browser settings, bookmarks, bookmark this page, history, about,
  legal.
* Settings: home page, text size, JavaScript, images, mobile or desktop
  sites, clear cookies and cache, clear history.
* On-screen keyboard for web pages and the address box.
* Popup windows cover the page; back on their first page closes them.

### E-ink
* Screen updates through FBInk (libeink), one at a time with the REAGL
  waveform, and a full-quality refresh once the screen settles.

### Launching
* KOReader plugin (Kindle and Kobo): Tools → KOBrowser. KOReader is paused
  while the browser runs.
* Kindle: launcher shortcut (KPP Mods Apps tab, library) and KUAL entry.
* Kobo: NickelMenu entry. Nickel is paused, not restarted, so the return is
  instant.

### Tested on
* Kobo Libra 2
* Kindle Paperwhite 2024 (firmware 5.20.2)
