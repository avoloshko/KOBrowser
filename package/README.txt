KOBrowser: a real web browser for Kindle and Kobo
=================================================

A full, modern web browser (built on Chromium: current Blink + V8) that draws
straight to the e-ink screen. Needs a jailbroken Kindle, or a Kobo with
KOReader or NickelMenu.

Install
-------
Kobo:   connect over USB, unzip kobrowser-kobo-<version>.zip into the drive's
        root (it creates .adds/kobrowser, the KOReader plugin and a
        NickelMenu entry).
Kindle: connect over USB, unzip kobrowser-kindle-<version>.zip into the
        drive's root (kobrowser/, the KOReader plugin, a launcher shortcut in
        documents/ and a KUAL extension).
Then restart KOReader once.

Start
-----
* KOReader: Tools menu -> KOBrowser (Open home page, Open URL...).
  KOReader stays in memory and comes back when you exit the browser.
* Kobo without KOReader: NickelMenu -> KOBrowser.
* Kindle without KOReader: the KOBrowser app (KPP Mods launcher's Apps tab,
  or the library: documents/KOBrowser.sh), or KUAL -> KOBrowser.

In the browser
--------------
The toolbar, like the Kindle's own browser: Back, Forward, the address box
(type a web address or words to search), Reload, the menu and X (exit).
Menu: Browser settings (home page, text size, JavaScript, images,
mobile/desktop websites, clear cookies and history), Bookmarks,
Bookmark this page, History, About this browser, Legal.
A tap outside the menu closes it.
The keyboard opens when you tap a text box; its Hide key closes it.
A link that opens a new window covers the page; Back returns to it.

Troubleshooting
---------------
Log: /tmp/kobrowser.log (Kobo), /var/tmp/kobrowser.log (Kindle).
Touch lands in the wrong place: set FBDEV_TOUCH_SWAP_XY / FBDEV_TOUCH_MIRROR_X /
FBDEV_TOUCH_MIRROR_Y (1 or 0) before run.sh (KOReader passes its own values).
More: docs/DEVICES.md in the project's repository.

Licenses: see licenses/ (KOBrowser is BSD-3-Clause; libeink is GPL-3.0).
