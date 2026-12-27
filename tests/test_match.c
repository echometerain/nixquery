#include "match.h"
#include "test.h"

static const Entry ripgrep = {"ripgrep", "ripgrep", "15.2.0",
                              "Utility that combines the usability of The Silver Searcher with grep"};
static const Entry benchstat = {"emacsPackages.benchstat", "benchstat", "1.0", "Compare benchmarks in Emacs"};
static const Entry foo = {"emacsPackages.foo", "emacs-foo", "1.0", "Emacs mode"};
static const Entry nodejs = {"nodejs", "nodejs", "24", "Event-driven I/O framework for Node.js"};
static const Entry python = {"python314", "python3.14", "3.14", "High-level language"};
static const Entry twilight = {"zen-browser#twilight", "zen-twilight", "1.0", "Firefox-based browser"};
static const Entry firefox = {"firefox", "firefox", "162", "Web browser"};
static const Entry set_firefox = {"emacsPackages.firefox", "firefox", "1", ""};
static const Entry libreoffice = {"libreoffice", "libreoffice", "26", ""};
static const Entry gimp = {"gimp", "gimp", "3", ""};

static Rank rank(const char *first, const char *second, const Entry *entry) {
  StrList words = {0};
  list_add(&words, first);
  if (second) list_add(&words, second);
  Rank result = match_entry(entry, &words);
  list_free(&words);
  return result;
}

int main(void) {
  CHECK(rank("ripgrep", NULL, &ripgrep) == EXACT);
  CHECK(rank("RIP", NULL, &ripgrep) == PREFIX);
  CHECK(rank("grep", NULL, &ripgrep) == CONTAINS);
  CHECK(rank("silver", NULL, &ripgrep) == DESCRIPTION);
  CHECK(rank("emacs", NULL, &benchstat) == NO_MATCH);
  CHECK(rank("emacs", NULL, &foo) == NO_MATCH);
  CHECK(rank("benchstat", NULL, &benchstat) == EXACT);
  CHECK(rank("emacspackages.ben", NULL, &benchstat) == PREFIX);
  CHECK(rank("emacsPackages.benchstat", NULL, &benchstat) == EXACT);
  CHECK(rank("emacsPackages.", NULL, &benchstat) == PREFIX);
  CHECK(rank("Packages.ben", NULL, &benchstat) == NO_MATCH);
  CHECK(rank("node.js", NULL, &nodejs) == DESCRIPTION);
  CHECK(rank("python3.14", NULL, &python) == DESCRIPTION);
  CHECK(rank("zen", NULL, &twilight) == NO_MATCH);
  CHECK(rank("zen-browser#", NULL, &twilight) == PREFIX);
  CHECK(rank("zen-browser#twilight", NULL, &twilight) == EXACT);
  CHECK(rank("zen-browser.twilight", NULL, &twilight) == NO_MATCH);
  CHECK(rank("twi", NULL, &twilight) == PREFIX);
  CHECK(rank("firefox", NULL, &twilight) == DESCRIPTION);
  /* "default" says nothing, so its pname counts as its name. */
  static const Entry unnamed = {"sync-flake#default", "clipboard-sync", "1", ""};
  CHECK(rank("clipboard-sync", NULL, &unnamed) == EXACT);
  CHECK(rank("sync-flake", NULL, &unnamed) == NO_MATCH);
  static const Entry parser = {"rubyPackages.http_parser.rb", "ruby3.4-http_parser.rb", "1", ""};
  CHECK(rank("HTTP_parser.rb", NULL, &parser) == EXACT); /* a name with a dot */
  CHECK(rank("rubyPackages.http_parser.rb", NULL, &parser) == EXACT);
  CHECK(rank("parser.rb", NULL, &parser) == NO_MATCH);
  static const Entry dotted = {"tools#calc.gui", "calc", "1", ""};
  CHECK(rank("tools#", NULL, &dotted) == PREFIX);
  CHECK(rank("tools#calc.gui", NULL, &dotted) == EXACT);
  CHECK_STR(entry_own_name(&dotted), "calc.gui");
  CHECK(rank("rip", "fast", &ripgrep) == NO_MATCH);
  CHECK(rank("fast", "rip", &ripgrep) == NO_MATCH);
  CHECK(rank("rip", "silver", &ripgrep) == DESCRIPTION);

  /* With * or ? a word is for the whole name. */
  CHECK(rank("RIP*", NULL, &ripgrep) == CONTAINS);
  CHECK(rank("r?pgrep", NULL, &ripgrep) == CONTAINS);
  CHECK(rank("grep*", NULL, &ripgrep) == NO_MATCH);
  CHECK(rank("*silver*", NULL, &ripgrep) == NO_MATCH);
  CHECK(rank("rip*", "silver", &ripgrep) == DESCRIPTION);
  CHECK(rank("bench*", NULL, &benchstat) == CONTAINS);
  CHECK(rank("emacs*", NULL, &benchstat) == NO_MATCH);
  CHECK(rank("emacspackages.b*t", NULL, &benchstat) == CONTAINS);
  CHECK(rank("*Packages.ben", NULL, &benchstat) == PREFIX);
  CHECK(rank("emacs*.", NULL, &benchstat) == PREFIX);
  CHECK(rank("emacs*.", NULL, &ripgrep) == NO_MATCH);
  CHECK(rank("python3.*", NULL, &python) == DESCRIPTION);
  CHECK(rank("zen*#*", NULL, &twilight) == CONTAINS);
  CHECK(match_similar(&firefox, "firefo?x") == -1);

  CHECK(match_distance("ripgrpe", "ripgrep") == 1);
  CHECK(match_distance("", "abc") == 3);
  CHECK(match_distance("ABC", "abc") == 0);
  CHECK(match_distance("kitten", "sitting") == 3);

  CHECK(match_similar(&firefox, "firefx") == 1);
  CHECK(match_similar(&ripgrep, "ripgrpe") == 1);
  CHECK(match_similar(&libreoffice, "libreofice") == 1);
  CHECK(match_similar(&benchstat, "emacspakages.ben") == 1);
  CHECK(match_similar(&benchstat, "emacspakages.") == 1);
  CHECK(match_similar(&benchstat, "emacspakages.foo") == -1);
  CHECK(match_similar(&gimp, "gmp") == -1);
  CHECK(match_similar(&set_firefox, "firefx") == -1);
  CHECK(match_similar_in_set(&set_firefox, "firefx") == 1);
  CHECK(match_similar_in_set(&firefox, "firefx") == -1 && match_similar_in_set(&set_firefox, "x.firefx") == -1);
  CHECK(match_similar(&twilight, "twilihgt") == 1);
  static const Entry beta = {"firefox-beta", "firefox", "163", ""};
  CHECK(match_similar(&beta, "firefx") == -1); /* by attribute only, or every variant is listed */
  CHECK(match_similar(&firefox, "chromium") == -1);
  CHECK(match_similar(&firefox, "fierfxo") == -1); /* two edits, one allowed */

  CHECK(match_pattern("firefox", "FIRE"));
  CHECK(match_pattern("firefox", "fire*"));
  CHECK(match_pattern("firefox", "f?refox"));
  CHECK(!match_pattern("firefox", "fox*"));
  CHECK(match_pattern("libsigc++", "c++"));
  CHECK(!match_pattern("libsigc", "c++"));
  CHECK(!match_pattern("firefox", "["));
  CHECK(!match_pattern("firefox", "[f]*"));
  CHECK(match_pattern("a[b", "*[b"));
  CHECK(match_pattern("a\\b", "a\\*"));
  CHECK(match_pattern("abcabd", "*ab?"));
  CHECK(match_pattern("abc", "abc*") && match_pattern("abc", "**") && match_pattern("", "*"));
  CHECK(!match_pattern("ab", "ab?") && !match_pattern("", "?") && !match_pattern("abcx", "*abc"));

  CHECK_STR(entry_own_name(&benchstat), "benchstat");
  CHECK_STR(entry_own_name(&twilight), "twilight");
  CHECK_STR(entry_own_name(&ripgrep), "ripgrep");
  CHECK(entry_top_level(&ripgrep) && !entry_top_level(&benchstat) && !entry_top_level(&twilight));
  return TEST_RESULT();
}
