// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// kindle patch: bookmarks, history and settings for the e-reader toolbar, and
// the local pages that show them (file:// pages in <user-data-dir>/kindle/).
// The pages are plain HTML (they work with JavaScript turned off) and act
// through links and forms whose URL query (bookmarks.html?del=3, ...)
// HandleNavigation() picks up once such a URL commits.

#ifndef CONTENT_SHELL_BROWSER_KINDLE_BROWSER_DATA_H_
#define CONTENT_SHELL_BROWSER_KINDLE_BROWSER_DATA_H_

#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/timer/timer.h"
#include "url/gurl.h"

namespace base {
class SequencedTaskRunner;
}

namespace content {

class BrowserContext;
class WebContents;

class KindleBrowserData {
 public:
  enum class Page { kBookmarks, kHistory, kSettings, kAbout, kLegal };

  struct Entry {
    GURL url;
    std::u16string title;
    double time = 0;  // seconds since the epoch
  };

  struct Settings {
    std::string home;
    int zoom = 100;     // percent
    bool mobile = true; // mobile user agent
    bool javascript = true;
    bool images = true;
  };

  static KindleBrowserData* Get();

  // Loads the saved data on first use and applies the zoom setting.
  void Init(BrowserContext* context);

  const Settings& settings() const { return settings_; }

  // The mobile user agent, derived from content_shell's own.
  const std::string& MobileUserAgent();

  // Applies the JavaScript and images settings to |web_contents| (a no-op
  // when they are applied already).
  void ApplyWebPreferences(WebContents* web_contents);

  // History.
  void RecordVisit(const GURL& url, const std::u16string& title);
  void UpdateTitle(const GURL& url, const std::u16string& title);

  // Bookmarks.
  bool IsBookmarked(const GURL& url) const;
  void ToggleBookmark(const GURL& url, const std::u16string& title);

  // Writes pending changes now (before exiting).
  void Flush();

  // Writes the page and returns its file:// URL. |current| is the page the
  // user was on (offered as the home page in the settings).
  GURL ShowPage(Page page, const GURL& current);

  // True for URLs of our own pages.
  bool IsOwnPage(const GURL& url) const;

  // Called when |url| committed in |web_contents|: runs the command in the
  // query of one of our pages, then reloads that page without it.
  void HandleNavigation(WebContents* web_contents, const GURL& url);

 private:
  friend class base::NoDestructor<KindleBrowserData>;
  KindleBrowserData();
  ~KindleBrowserData();

  void Load();
  void ScheduleSave();
  void SaveNow();
  void ApplyZoom();
  void ClearBrowsingData();
  std::string PageHtml(Page page, const GURL& current);

  raw_ptr<BrowserContext> context_ = nullptr;
  base::FilePath dir_;
  Settings settings_;
  std::vector<Entry> bookmarks_;
  std::vector<Entry> history_;  // oldest first
  std::string message_;         // one-shot notice for the next page
  std::string mobile_ua_;
  GURL last_web_page_;
  base::OneShotTimer save_timer_;
  scoped_refptr<base::SequencedTaskRunner> io_runner_;
};

}  // namespace content

#endif  // CONTENT_SHELL_BROWSER_KINDLE_BROWSER_DATA_H_
