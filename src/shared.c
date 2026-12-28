#include "shared.h"

#include <unistd.h>

#include "known.h"
#include "packages.h"

int next_option(int argc, char **argv, const struct option *options) {
  opterr = 0;
  /* What getopt reads next: afterwards, optind does not always say which one it was. */
  int next = optind;
  while (next < argc && (argv[next][0] != '-' || !argv[next][1])) next++;
  const char *text = next < argc ? argv[next] : "";
  int option = getopt_long(argc, argv, ":", options, NULL);
  if (option == '?') ui_error("unknown option %s; see: n$ --help", text);
  if (option == ':') ui_error("%s needs a value", text);
  return option == ':' ? '?' : option;
}

const char *only_argument(int argc, char **argv, const char *what) {
  static const struct option none[] = {{0}};
  int option = next_option(argc, argv, none);
  if (option == '?') return NULL;
  if (argc - optind == 1 && *argv[optind]) return argv[optind];
  ui_error("%s needs one %s", argv[0], what);
  return NULL;
}

Installed load_installed(const App *app) {
  Known known = known_load(&app->config);
  return installed_load(&known);
}

void find_attributes(const App *app, Installed *installed) {
  PackageList packages = packages_load(&app->config);
  packages_match(&packages, installed);
  packages_free(&packages);
}

Installed load_matched(const App *app) {
  Installed installed = load_installed(app);
  find_attributes(app, &installed);
  return installed;
}
