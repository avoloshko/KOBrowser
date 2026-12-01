// Copyright 2026 The KOBrowser Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/shell/browser/kindle_browser_data.h"

#include <algorithm>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/important_file_writer.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/shell/browser/shell.h"
#include "content/shell/browser/shell_content_browser_client.h"
#include "net/base/filename_util.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "ui/base/page_transition_types.h"

namespace content {

namespace {

constexpr size_t kMaxHistory = 500;
constexpr base::TimeDelta kSaveDelay = base::Seconds(3);

const char* PageName(KindleBrowserData::Page page) {
  switch (page) {
    case KindleBrowserData::Page::kBookmarks:
      return "bookmarks";
    case KindleBrowserData::Page::kHistory:
      return "history";
    case KindleBrowserData::Page::kSettings:
      return "settings";
    case KindleBrowserData::Page::kAbout:
      return "about";
    case KindleBrowserData::Page::kLegal:
      return "legal";
  }
  return "about";
}

base::ListValue EntriesToList(const std::vector<KindleBrowserData::Entry>& v) {
  base::ListValue list;
  for (const auto& e : v) {
    list.Append(base::DictValue()
                    .Set("url", e.url.spec())
                    .Set("title", e.title)
                    .Set("time", e.time));
  }
  return list;
}

std::vector<KindleBrowserData::Entry> ListToEntries(const base::ListValue& l) {
  std::vector<KindleBrowserData::Entry> v;
  for (const base::Value& item : l) {
    const base::DictValue* d = item.GetIfDict();
    if (!d) {
      continue;
    }
    KindleBrowserData::Entry e;
    if (const std::string* url = d->FindString("url")) {
      e.url = GURL(*url);
    }
    if (const std::string* title = d->FindString("title")) {
      e.title = base::UTF8ToUTF16(*title);
    }
    e.time = d->FindDouble("time").value_or(0);
    if (e.url.is_valid()) {
      v.push_back(std::move(e));
    }
  }
  return v;
}

std::string ToJson(const base::ValueView& v) {
  return base::WriteJson(v).value_or("null");
}

std::string ReadFile(const base::FilePath& path) {
  base::ScopedAllowBlockingForTesting allow_blocking;  // small, once
  std::string s;
  base::ReadFileToString(path, &s);
  return s;
}

void WriteFile(const base::FilePath& path, const std::string& data) {
  base::CreateDirectory(path.DirName());
  base::ImportantFileWriter::WriteFileAtomically(path, data);
}

double Now() {
  return base::Time::Now().InSecondsFSinceUnixEpoch();
}

// ---------------------------------------------------------------------------
// Pages: plain HTML styled for e-ink, no JavaScript (it may be turned off).

constexpr char kStyle[] = R"(<!doctype html>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width">
<style>
body { font: 18px sans-serif; margin: 0; padding: 4px 16px 32px; color: #000; background: #fff; }
h1 { font-size: 26px; margin: 14px 0 10px; }
h2 { font-size: 20px; margin: 26px 0 6px; }
a { color: #000; }
ul { list-style: none; margin: 0; padding: 0; border-top: 1px solid #000; }
li { display: flex; align-items: center; border-bottom: 1px solid #000; }
li a.go { flex: 1; min-width: 0; display: block; padding: 12px 0; text-decoration: none; }
.t { display: block; font-weight: bold; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.u { display: block; font-size: 14px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.when { font-size: 14px; padding-left: 12px; white-space: nowrap; }
.x { padding: 12px 0 12px 16px; font-size: 15px; }
.btn { display: inline-block; font: inherit; color: #000; background: #fff; border: 2px solid #000;
       border-radius: 6px; padding: 10px 16px; margin: 6px 8px 6px 0; text-decoration: none; }
.day { font-weight: bold; margin: 20px 0 6px; }
.msg { border: 2px solid #000; padding: 10px 12px; margin: 10px 0; font-weight: bold; }
.note { font-size: 14px; margin: 2px 0 8px; }
label { display: block; padding: 9px 0; }
input[type=radio], input[type=checkbox] { width: 24px; height: 24px; vertical-align: middle; margin: 0 12px 0 0; }
input[type=text] { font: inherit; width: 100%; box-sizing: border-box; padding: 9px; border: 2px solid #000; border-radius: 4px; }
p { line-height: 1.4; }
</style>
)";

std::string Esc(std::string_view s) {
  return base::EscapeForHTML(s);
}
std::string Esc(std::u16string_view s) {
  return base::UTF16ToUTF8(base::EscapeForHTML(s));
}

std::string EntryRow(const KindleBrowserData::Entry& e,
                     const std::string& extra) {
  const std::string url = Esc(e.url.spec());
  return "<li><a class=\"go\" href=\"" + url + "\"><span class=\"t\">" +
         (e.title.empty() ? url : Esc(e.title)) + "</span><span class=\"u\">" +
         url + "</span></a>" + extra + "</li>\n";
}

std::string DayLabel(const base::Time& t) {
  static constexpr const char* kDays[] = {"Sunday",   "Monday", "Tuesday",
                                          "Wednesday", "Thursday", "Friday",
                                          "Saturday"};
  static constexpr const char* kMonths[] = {
      "January", "February", "March",     "April",   "May",      "June",
      "July",    "August",   "September", "October", "November", "December"};
  base::Time::Exploded d, now, yesterday;
  t.LocalExplode(&d);
  base::Time::Now().LocalExplode(&now);
  (base::Time::Now() - base::Days(1)).LocalExplode(&yesterday);
  auto same = [](const base::Time::Exploded& a, const base::Time::Exploded& b) {
    return a.year == b.year && a.month == b.month &&
           a.day_of_month == b.day_of_month;
  };
  if (same(d, now)) {
    return "Today";
  }
  if (same(d, yesterday)) {
    return "Yesterday";
  }
  std::string label = std::string(kDays[d.day_of_week % 7]) + ", " +
                      kMonths[(d.month + 11) % 12] + " " +
                      base::NumberToString(d.day_of_month);
  if (d.year != now.year) {
    label += ", " + base::NumberToString(d.year);
  }
  return label;
}

std::string Radio(const char* name, const std::string& value, bool checked,
                  const std::string& label) {
  return std::string("<label><input type=\"radio\" name=\"") + name +
         "\" value=\"" + value + "\"" + (checked ? " checked" : "") + ">" +
         label + "</label>\n";
}

std::string Checkbox(const char* name, bool checked, const std::string& label) {
  return std::string("<label><input type=\"checkbox\" name=\"") + name +
         "\" value=\"1\"" + (checked ? " checked" : "") + ">" + label +
         "</label>\n";
}

constexpr char kAboutText[] = R"(
<p>A real web browser for e-readers: the Chromium web engine (Blink and
V8), drawing straight to the e-ink screen. It runs on jailbroken Kindles and
on Kobo readers.</p>
<h2>Tips</h2>
<p>Tap a text box to type; the keyboard's <b>Hide</b> key closes it.<br>
Links that open a new window: tap the back button to return to the page
you came from.<br>
Bigger text, no images or no JavaScript: menu, <b>Browser settings</b>.</p>
)";

constexpr char kLegalText[] = R"(
<h2>KOBrowser</h2>
<p>Copyright The KOBrowser Authors. Licensed under the BSD 3-Clause
license.</p>
<h2>Chromium</h2>
<p>Copyright The Chromium Authors. Licensed under the BSD 3-Clause license.
Chromium includes third-party software under their own licenses (MIT, BSD,
Apache 2.0, LGPL, MPL and others); see the LICENSE files in the Chromium
source tree at https://source.chromium.org/chromium.</p>
<h2>FBInk</h2>
<p>E-ink screen refresh uses FBInk, copyright NiLuJe, licensed under the GNU
General Public License version 3 or later. Source code:
https://github.com/NiLuJe/FBInk</p>
<h2>GNU C Library</h2>
<p>The bundled C library is licensed under the GNU Lesser General Public
License version 2.1 or later. Source code: https://sourceware.org/glibc/</p>
<h2>Fonts</h2>
<p>Text is drawn with the fonts already on the device (KOReader's and the
system's), under their own licenses.</p>
<h2>No warranty</h2>
<p>This software is provided "as is", without warranty of any kind.</p>
)";

}  // namespace

// static
KindleBrowserData* KindleBrowserData::Get() {
  static base::NoDestructor<KindleBrowserData> data;
  return data.get();
}

KindleBrowserData::KindleBrowserData() = default;
KindleBrowserData::~KindleBrowserData() = default;

void KindleBrowserData::Init(BrowserContext* context) {
  if (context_) {
    return;
  }
  context_ = context;
  dir_ = context->GetPath().AppendASCII("kindle");
  io_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::BLOCK_SHUTDOWN});
  Load();
  ApplyZoom();
}

void KindleBrowserData::Load() {
  if (auto d = base::JSONReader::ReadDict(
          ReadFile(dir_.AppendASCII("settings.json")), base::JSON_PARSE_RFC)) {
    if (const std::string* home = d->FindString("home")) {
      settings_.home = *home;
    }
    settings_.zoom = std::clamp(d->FindInt("zoom").value_or(100), 50, 300);
    settings_.mobile = d->FindBool("mobile").value_or(true);
    settings_.javascript = d->FindBool("javascript").value_or(true);
    settings_.images = d->FindBool("images").value_or(true);
  }
  if (auto l = base::JSONReader::ReadList(
          ReadFile(dir_.AppendASCII("bookmarks.json")), base::JSON_PARSE_RFC)) {
    bookmarks_ = ListToEntries(*l);
  }
  if (auto l = base::JSONReader::ReadList(
          ReadFile(dir_.AppendASCII("history.json")), base::JSON_PARSE_RFC)) {
    history_ = ListToEntries(*l);
  }
}

void KindleBrowserData::ScheduleSave() {
  save_timer_.Start(FROM_HERE, kSaveDelay,
                    base::BindOnce(&KindleBrowserData::SaveNow,
                                   base::Unretained(this)));
}

void KindleBrowserData::SaveNow() {
  if (!context_) {
    return;
  }
  save_timer_.Stop();
  base::DictValue settings;
  settings.Set("home", settings_.home);
  settings.Set("zoom", settings_.zoom);
  settings.Set("mobile", settings_.mobile);
  settings.Set("javascript", settings_.javascript);
  settings.Set("images", settings_.images);
  std::vector<std::pair<std::string, std::string>> files = {
      {"settings.json", ToJson(settings)},
      {"bookmarks.json", ToJson(EntriesToList(bookmarks_))},
      {"history.json", ToJson(EntriesToList(history_))},
      // Read by run.sh when started without a URL.
      {"home.txt", settings_.home},
  };
  for (auto& [name, data] : files) {
    io_runner_->PostTask(FROM_HERE, base::BindOnce(&WriteFile,
                                                   dir_.AppendASCII(name),
                                                   std::move(data)));
  }
}

void KindleBrowserData::Flush() {
  if (save_timer_.IsRunning()) {
    SaveNow();
  }
}

void KindleBrowserData::ApplyZoom() {
  HostZoomMap::GetDefaultForBrowserContext(context_)->SetDefaultZoomLevel(
      blink::ZoomFactorToZoomLevel(settings_.zoom / 100.0));
}

void KindleBrowserData::ClearBrowsingData() {
  context_->GetBrowsingDataRemover()->Remove(
      base::Time(), base::Time::Max(),
      BrowsingDataRemover::DATA_TYPE_ON_STORAGE_PARTITION,
      BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB |
          BrowsingDataRemover::ORIGIN_TYPE_PROTECTED_WEB);
}

const std::string& KindleBrowserData::MobileUserAgent() {
  if (mobile_ua_.empty()) {
    // "Mozilla/5.0 (X11; Linux armv7l) AppleWebKit/537.36 (KHTML, like Gecko)
    //  Chrome/N.0.0.0 Safari/537.36" -> the same as Chrome on Android.
    std::string ua = ShellContentBrowserClient::Get()->GetUserAgent();
    const size_t open = ua.find('(');
    const size_t close = ua.find(')', open);
    if (open != std::string::npos && close != std::string::npos) {
      ua.replace(open + 1, close - open - 1, "Linux; Android 10; K");
    }
    const size_t safari = ua.rfind(" Safari/");
    if (safari != std::string::npos) {
      ua.insert(safari, " Mobile");
    }
    mobile_ua_ = ua;
  }
  return mobile_ua_;
}

void KindleBrowserData::RecordVisit(const GURL& url,
                                    const std::u16string& title) {
  if (!history_.empty() && history_.back().url == url) {
    history_.back().time = Now();
  } else {
    history_.push_back({url, title, Now()});
    if (history_.size() > kMaxHistory) {
      history_.erase(history_.begin(),
                     history_.begin() + (history_.size() - kMaxHistory));
    }
  }
  ScheduleSave();
}

void KindleBrowserData::UpdateTitle(const GURL& url,
                                    const std::u16string& title) {
  if (!title.empty() && !history_.empty() && history_.back().url == url &&
      history_.back().title != title) {
    history_.back().title = title;
    ScheduleSave();
  }
}

bool KindleBrowserData::IsBookmarked(const GURL& url) const {
  return std::ranges::any_of(bookmarks_,
                             [&](const Entry& e) { return e.url == url; });
}

void KindleBrowserData::ToggleBookmark(const GURL& url,
                                       const std::u16string& title) {
  if (!url.is_valid() || IsOwnPage(url)) {
    return;
  }
  auto it = std::ranges::find_if(bookmarks_,
                                 [&](const Entry& e) { return e.url == url; });
  if (it != bookmarks_.end()) {
    bookmarks_.erase(it);
  } else {
    bookmarks_.push_back({url, title, Now()});
  }
  SaveNow();
}

bool KindleBrowserData::IsOwnPage(const GURL& url) const {
  base::FilePath path;
  return context_ && url.SchemeIsFile() && net::FileURLToFilePath(url, &path) &&
         dir_.AppendASCII("pages").IsParent(path);
}

std::string KindleBrowserData::PageHtml(Page page, const GURL& current) {
  static constexpr const char* kTitles[] = {
      "Bookmarks", "History", "Browser settings", "About this browser",
      "Legal"};
  const char* title = kTitles[static_cast<int>(page)];
  std::string h = std::string(kStyle) + "<title>" + title + "</title>\n<h1>" +
                  title + "</h1>\n";
  if (!message_.empty()) {
    h += "<div class=\"msg\">" + Esc(std::exchange(message_, std::string())) +
         "</div>\n";
  }

  switch (page) {
    case Page::kBookmarks:
      if (bookmarks_.empty()) {
        h += "<p>No bookmarks yet. To add one, open a page, tap the menu "
             "button and choose <b>Bookmark this page</b>.</p>";
        break;
      }
      h += "<ul>\n";
      for (size_t i = bookmarks_.size(); i-- > 0;) {
        h += EntryRow(bookmarks_[i], "<a class=\"x\" href=\"bookmarks.html?del=" +
                                         base::NumberToString(i) +
                                         "\">Remove</a>");
      }
      h += "</ul>\n";
      break;

    case Page::kHistory: {
      if (history_.empty()) {
        h += "<p>No pages visited yet.</p>";
        break;
      }
      h += "<a class=\"btn\" href=\"history.html?clear=1\">Clear history</a>\n";
      std::string day;
      for (size_t i = history_.size(); i-- > 0;) {
        const base::Time t =
            base::Time::FromSecondsSinceUnixEpoch(history_[i].time);
        const std::string label = DayLabel(t);
        if (label != day) {
          h += (day.empty() ? "" : "</ul>\n") +
               ("<div class=\"day\">" + label + "</div>\n<ul>\n");
          day = label;
        }
        base::Time::Exploded e;
        t.LocalExplode(&e);
        h += EntryRow(history_[i],
                      base::StringPrintf("<span class=\"when\">%02d:%02d</span>",
                                         e.hour, e.minute));
      }
      h += "</ul>\n";
      break;
    }

    case Page::kSettings: {
      h += "<form action=\"settings.html\" method=\"get\">\n"
           "<input type=\"hidden\" name=\"save\" value=\"1\">\n"
           "<h2>Home page</h2>\n"
           "<input type=\"text\" name=\"home\" inputmode=\"url\" "
           "autocomplete=\"off\" value=\"" +
           Esc(settings_.home) + "\">\n";
      if (current.SchemeIsHTTPOrHTTPS()) {
        h += "<p class=\"note\">The page you were on: " + Esc(current.spec()) +
             "</p><a class=\"btn\" href=\"settings.html?usecurrent=1\">Use "
             "that page</a>\n";
      }
      h += "<h2>Text size</h2>\n";
      for (int z : {100, 125, 150, 175, 200}) {
        h += Radio("zoom", base::NumberToString(z), z == settings_.zoom,
                   base::NumberToString(z) + "%" +
                       (z == 100 ? " (normal)" : ""));
      }
      h += "<h2>Pages</h2>\n" +
           Checkbox("js", settings_.javascript, "JavaScript") +
           "<p class=\"note\">Off: faster, but many sites stop working.</p>\n" +
           Checkbox("img", settings_.images, "Show images") +
           "<h2>Websites</h2>\n" +
           Radio("ua", "mobile", settings_.mobile,
                 "Mobile versions (lighter, faster)") +
           Radio("ua", "desktop", !settings_.mobile, "Desktop versions") +
           "<p><button class=\"btn\" type=\"submit\"><b>Save</b></button></p>\n"
           "</form>\n"
           "<h2>Privacy</h2>\n"
           "<a class=\"btn\" href=\"settings.html?clear=data\">Clear cookies "
           "and cache</a>\n"
           "<p class=\"note\">Clearing cookies signs you out of websites.</p>\n"
           "<a class=\"btn\" href=\"settings.html?clear=history\">Clear "
           "history</a>\n";
      break;
    }

    case Page::kAbout: {
      const std::string ua = settings_.mobile
                                 ? MobileUserAgent()
                                 : ShellContentBrowserClient::Get()->GetUserAgent();
      std::string version;
      const size_t chrome = ua.find("Chrome/");
      if (chrome != std::string::npos) {
        version = ua.substr(chrome + 7, ua.find(' ', chrome) - chrome - 7);
      }
      h += "<p><b>KOBrowser</b>, built on Chromium " + Esc(version) + "</p>" +
           kAboutText +
           "<h2>Details</h2>\n<p class=\"note\" style=\"word-break: "
           "break-all\">User agent: " +
           Esc(ua) + "<br>Data folder: " +
           Esc(context_->GetPath().AsUTF8Unsafe()) + "</p>\n";
      break;
    }

    case Page::kLegal:
      h += kLegalText;
      break;
  }
  return h;
}

GURL KindleBrowserData::ShowPage(Page page, const GURL& current) {
  const base::FilePath path = dir_.AppendASCII("pages").AppendASCII(
      std::string(PageName(page)) + ".html");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;  // a few KB
    WriteFile(path, PageHtml(page, current));
  }
  return net::FilePathToFileURL(path);
}

void KindleBrowserData::ApplyWebPreferences(WebContents* web_contents) {
  blink::web_pref::WebPreferences prefs =
      web_contents->GetOrCreateWebPreferences();
  if (prefs.javascript_enabled == settings_.javascript &&
      prefs.images_enabled == settings_.images) {
    return;
  }
  prefs.javascript_enabled = settings_.javascript;
  prefs.images_enabled = settings_.images;
  web_contents->SetWebPreferences(prefs);
}

void KindleBrowserData::HandleNavigation(WebContents* web_contents,
                                         const GURL& url) {
  if (url.SchemeIsHTTPOrHTTPS()) {
    last_web_page_ = url;
    RecordVisit(url, web_contents->GetTitle());
    return;
  }
  if (!IsOwnPage(url) || !url.has_query()) {
    return;
  }

  Page page = Page::kAbout;
  const std::string name = url.ExtractFileName();
  for (Page p : {Page::kBookmarks, Page::kHistory, Page::kSettings,
                 Page::kAbout, Page::kLegal}) {
    if (name == std::string(PageName(p)) + ".html") {
      page = p;
    }
  }

  std::string del, clear, home, zoom, ua;
  bool save = false, js = false, img = false, use_current = false;
  for (net::QueryIterator it(url); !it.IsAtEnd(); it.Advance()) {
    const std::string_view key = it.GetKey();
    const std::string& value = it.GetUnescapedValue();
    if (key == "del") {
      del = value;
    } else if (key == "clear") {
      clear = value;
    } else if (key == "save") {
      save = true;
    } else if (key == "home") {
      home = value;
    } else if (key == "zoom") {
      zoom = value;
    } else if (key == "ua") {
      ua = value;
    } else if (key == "js") {
      js = true;
    } else if (key == "img") {
      img = true;
    } else if (key == "usecurrent") {
      use_current = true;
    }
  }

  if (page == Page::kBookmarks && !del.empty()) {
    size_t i;
    if (base::StringToSizeT(del, &i) && i < bookmarks_.size()) {
      bookmarks_.erase(bookmarks_.begin() + i);
      SaveNow();
    }
  } else if (page == Page::kHistory && !clear.empty()) {
    history_.clear();
    SaveNow();
  } else if (page == Page::kSettings && save) {
    if (!home.empty() && !GURL(home).has_scheme()) {
      home = "https://" + home;
    }
    if (home.empty() || GURL(home).is_valid()) {
      settings_.home = home;
    }
    int z;
    if (base::StringToInt(zoom, &z)) {
      settings_.zoom = std::clamp(z, 50, 300);
    }
    settings_.mobile = ua != "desktop";
    settings_.javascript = js;
    settings_.images = img;
    ApplyZoom();
    for (Shell* shell : Shell::windows()) {
      ApplyWebPreferences(shell->web_contents());
    }
    SaveNow();
    message_ = "Saved.";
  } else if (page == Page::kSettings && use_current &&
             last_web_page_.is_valid()) {
    settings_.home = last_web_page_.spec();
    SaveNow();
    message_ = "Home page set.";
  } else if (page == Page::kSettings && clear == "data") {
    ClearBrowsingData();
    message_ = "Cookies and cache cleared.";
  } else if (page == Page::kSettings && clear == "history") {
    history_.clear();
    SaveNow();
    message_ = "History cleared.";
  }

  // Show the page again, updated, in place of this entry.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<WebContents> wc, const GURL& page_url) {
                       if (!wc) {
                         return;
                       }
                       // Forms and links added an entry; drop the copy of
                       // this page before it, so Back leaves the page.
                       NavigationController& c = wc->GetController();
                       const int i = c.GetLastCommittedEntryIndex();
                       if (i > 0 && c.GetEntryAtIndex(i - 1)
                                            ->GetURL()
                                            .ReplaceComponents([] {
                                              GURL::Replacements r;
                                              r.ClearQuery();
                                              r.ClearRef();
                                              return r;
                                            }()) == page_url) {
                         c.RemoveEntryAtIndex(i - 1);
                       }
                       NavigationController::LoadURLParams params(page_url);
                       params.should_replace_current_entry = true;
                       params.transition_type =
                           ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
                       wc->GetController().LoadURLWithParams(params);
                     },
                     web_contents->GetWeakPtr(),
                     ShowPage(page, last_web_page_)));
}

}  // namespace content
