#include <stdlib.h>

#include "store_path.h"
#include "str.h"
#include "test.h"

#define HASH "0123456789abcdfghijklmnpqrsvwxyz"
#define STORE "/nix/store/" HASH "-"

static void check_name(const char *name, const char *pname, const char *version, const char *output) {
  char *path = str_format(STORE "%s", name);
  StoreName parsed = store_name_parse(path);
  CHECK_STR(parsed.pname, pname);
  CHECK_STR(parsed.version, version);
  CHECK_STR(parsed.output, output);
}

static void test_strings(void) {
  char text[] = "a\t\tb";
  char *rest = text;
  CHECK_STR(str_next(&rest, '\t'), "a");
  CHECK_STR(str_next(&rest, '\t'), "");
  CHECK_STR(str_next(&rest, '\t'), "b");
  CHECK(str_next(&rest, '\t') == NULL);

  CHECK(str_contains("The Silver Searcher", "silver"));
  CHECK(!str_contains("abc", "abcd"));
  CHECK(str_contains("abc", ""));
  CHECK(str_starts("ripgrep", "RIP"));
  CHECK(!str_starts("rip", "ripgrep"));

  StrList list = {0};
  list_add(&list, "one");
  list_add(&list, "two");
  CHECK(list.count == 2 && list_has(&list, "two") && !list_has(&list, "three"));
  list_add(&list, "a");
  list_sort(&list);
  CHECK_STR(list.items[0], "a");
  CHECK(list_has_sorted(&list, "two") && !list_has_sorted(&list, "three"));
  CHECK(!list_has_sorted(&(StrList){0}, "two"));

  /* A list keeps its items when it grows. */
  StrList numbers = {0};
  for (int i = 0; i < 100; i++) list_add(&numbers, str_format("%d", i));
  for (int i = 0; i < 100; i++) CHECK_STR(numbers.items[i], str_format("%d", i));
}

static void check_deriver(const char *path, const char *deriver, const char *pname, const char *version, const char *output) {
  StoreName name = store_name_parse(path);
  store_name_from_deriver(path, deriver, &name);
  CHECK_STR(name.pname, pname);
  CHECK_STR(name.version, version);
  CHECK_STR(name.output, output);
}

int main(void) {
  check_deriver("bind-9.20-host", "bind-9.20.drv", "bind", "9.20", "host");
  check_deriver("bind-9.20-host", "unknown-deriver", "bind", "9.20-host", "");
  check_deriver("libreoffice-26-wrapped", "libreoffice-26-wrapped.drv", "libreoffice", "26-wrapped", "");
  check_deriver("etex-73-man", "etex-73-man.drv", "etex", "73", "man"); /* texlive's own way of splitting */
  check_deriver("scripts-extra", "scripts.drv", "scripts", "", "extra");
  check_deriver("bind-9.20", "bind-9.2.drv", "bind", "9.20", "");
  check_deriver("bind-9.20-host", ".drv", "bind", "9.20-host", "");
  CHECK(store_name_ambiguous("bind-9.20-host") && store_name_ambiguous("scripts-extra"));
  CHECK(!store_name_ambiguous("bind-9.20-man") && !store_name_ambiguous("bind-tools-9.20"));
  CHECK_STR(store_output("/nix/store/00000000000000000000000000000001-bind-9.20-host", "bind", "9.20"), "host");
  CHECK_STR(store_output("bind-9.20", "bind", "9.20"), "");
  CHECK_STR(store_output("scripts-extra", "scripts", ""), "extra");
  unsetenv("NIX_STORE_DIR");
  check_name("ripgrep-15.2.0", "ripgrep", "15.2.0", "");
  check_name("jq-1.8.2-bin", "jq", "1.8.2", "bin");
  check_name("python3.14-foo-1.2", "python3.14-foo", "1.2", "");
  check_name("gtk+3-3.24.52", "gtk+3", "3.24.52", "");
  check_name("at-spi2-core-2.62.1", "at-spi2-core", "2.62.1", "");
  check_name("home-manager-0-unstable-2026-08-06", "home-manager", "0-unstable-2026-08-06", "");
  check_name("texlive-2025-r78234-final-env-man", "texlive", "2025-r78234-final-env", "man");
  check_name("nix-info", "nix-info", "", "");
  check_name("nixos-enter", "nixos-enter", "", "");

  char *root = store_path_root(STORE "ripgrep-15.2.0/bin/rg");
  CHECK_STR(root, STORE "ripgrep-15.2.0");
  root = store_path_root(STORE "ripgrep-15.2.0");
  CHECK_STR(root, STORE "ripgrep-15.2.0");
  CHECK(store_path_root("/usr/bin/ls") == NULL);
  CHECK(store_path_root("/nix/store") == NULL);
  CHECK(store_path_root("/nix/store/") == NULL);

  test_strings();
  return TEST_RESULT();
}
