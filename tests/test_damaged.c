/* Damaged files and answers from Nix must not make n$ crash or read memory that is not its own. The
 * damage looks random but is the same in every run. After a crash, the input is still in the folder
 * that this prints first. Finds the most in a build with sanitizers, or under valgrind. */
#include <brotli/encode.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cache.h"
#include "commands.h"
#include "files.h"
#include "match.h"
#include "profiles.h"
#include "remote.h"
#include "store_path.h"
#include "test.h"

#define HASH "00000000000000000000000000000001"
#define VERSION "26.11.20261220.1fbe61b"
#define RELEASE "nixos/26.11/nixos-26.11.3221.1fbe61b5b277"
static char *base;

static size_t random_below(size_t limit) {
  static uint32_t state = 2463534242u; /* xorshift */
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return limit ? state % limit : 0;
}

/* A copy of the data with one to four changes. */
static Buffer damage(const char *data, size_t length) {
  static const char special[] = "\t\n\0-./*?\"\\{}[]#%\x1b\xc3\xff 09a";
  Buffer result = {0};
  buffer_add(&result, data, length);
  for (size_t changes = 1 + random_below(4); changes > 0 && result.length > 0; changes--) {
    size_t at = random_below(result.length), rest = result.length - at;
    size_t count = 1 + random_below(rest < 40 ? rest : 40);
    char *text = result.text + at;
    switch (random_below(5)) {
      case 0: text[0] = (char)random_below(256); break;
      case 1: text[0] = special[random_below(sizeof special - 1)]; break;
      case 2: /* leave a part out */
        memmove(text, text + count, rest - count + 1);
        result.length -= count;
        break;
      case 3: { /* repeat a part at the end */
        char part[40];
        memcpy(part, text, count);
        buffer_add(&result, part, count);
        break;
      }
      default: /* cut it short */
        result.length = at;
        text[0] = '\0';
    }
  }
  return result;
}

static void write_file(const char *name, const void *data, size_t length) {
  char *path = str_format("%s/%s", base, name), *folder = str_copy(path);
  *strrchr(folder, '/') = '\0';
  CHECK(folder_create(folder));
  FILE *file = fopen(path, "w");
  CHECK(file && fwrite(data, 1, length, file) == length);
  if (file) fclose(file);
}

static void write_damaged(const char *name, const char *text) {
  Buffer damaged = damage(text, strlen(text));
  write_file(name, damaged.text, damaged.length);
  free(damaged.text);
}

typedef int Function(const App *app, int argc, char **argv);

static void run_command(Function *function, bool terminal, char *first, char *second, char *third) {
  char *argv[] = {first, second, third, NULL};
  App app = {.ui = {.terminal = terminal, .colour = terminal, .width = 60},
             .config = {.flake = str_copy(""), .nixpkgs = str_copy("nixpkgs")}};
  optind = 1;
  int code = function(&app, third ? 3 : second ? 2 : 1, argv);
  CHECK(code >= 0 && code <= 2);
}

static void test_cache(void) {
  char *installed = str_format(
    "managed\t%s/store/" HASH "-system:\nknown\tsystem\nmanual\tfirefox-162.0\tfirefox\n"
    "from\tjq\tjq-1.8\tnixpkgs\tpkgs\nunused\tsystem\t%s/store/" HASH "-busybox-1.36\n"
    "package\t0\t2\tnixpkgs\tpkgs\t1024\tfirefox\t162.0\t0\t%s/store/" HASH "-firefox-162.0\n"
    "package\t2\t1\tnixpkgs\tkdePackages\t99\tkate\t26.08\t0\t%s/store/" HASH "-kate-26.08\t%s/store/" HASH "-kate-26.08-dev\n"
    "package\t1\t0\t\t\t7\tpython3.14-requests\t2.34\t0\t%s/store/" HASH "-python3.14-requests-2.34\n",
    base, base, base, base, base, base);
  static const char packages[] =
    "firefox\tfirefox\t162.0\tWeb browser\nkdePackages.kate\tkate\t26.08\tText editor\n"
    "python314Packages.requests\trequests\t2.34\tHTTP für Menschen\nkillall\tpsmisc\t23\t\n";
  static const char inputs[] = "path\t/nix/store/" HASH "-zen-1.0\tzen#default\npkg\tzen#default\tzen\t1.0\tBrowser\n";
  setenv("NIXQUERY_PROFILES", "", 1); /* so that the cache is up to date */
  for (int i = 0; i < 400; i++) {
    Buffer rows[3] = {damage(installed, strlen(installed)), damage(packages, strlen(packages)), damage(inputs, strlen(inputs))};
    CHECK(cache_write(INSTALLED_FILE, "\t", rows[0].text));
    CHECK(cache_write(PACKAGES_FILE, "nixpkgs\t", rows[1].text));
    CHECK(cache_write(INPUTS_FILE, "\t0", rows[2].text));
    for (int j = 0; j < 3; j++) free(rows[j].text);
    bool terminal = i % 2;
    run_command(command_list, terminal, "list", "--source", "--set");
    run_command(command_list, terminal, "list", "--manual", "fire*");
    run_command(command_search, terminal, "search", i % 3 ? "firefox" : "requets", NULL);
    run_command(command_has, terminal, "has", "firefox", NULL);
    run_command(command_path, terminal, "path", i % 3 ? "firefox" : "kate", NULL);
  }
}

/* Puts programs in place of Nix's, that print the files in the folder answers. */
static void replace_nix(void) {
  static const char script[] = "#!/bin/sh\ncat \"$ANSWERS/${0##*/}\"\n";
  static const char *const names[] = {"nix", "nix-instantiate", "nix-store"};
  for (int i = 0; i < 3; i++) {
    char *program = str_format("bin/%s", names[i]);
    write_file(program, script, strlen(script));
    write_file(str_format("answers/%s", names[i]), "", 0);
    CHECK(chmod(str_format("%s/%s", base, program), 0755) == 0);
  }
  setenv("ANSWERS", str_format("%s/answers", base), 1);
  setenv("PATH", str_format("%s/bin:%s", base, getenv("PATH")), 1);
}

static void test_nix(void) {
  setenv("NIXQUERY_PROFILES", str_format("%s/store/" HASH "-user-environment", base), 1);
  char *info = str_format("version\t162.0\nfullname\tfirefox-162.0\nlicense\tmpl20\nbuild\tgcc\t16.2\n"
                          "path\t%s/store/" HASH "-firefox-162.0\ninstall\t%s/store/" HASH "-firefox-162.0\n", base, base);
  char *paths = str_format("%s/store/" HASH "-firefox-162.0\n%s/store/" HASH "-bind-9.20-host\n%s/store/" HASH "-x-man\n",
                           base, base, base);
  char *manifest = str_format("{\"version\":3,\"elements\":{\"a\":{\"attrPath\":\"legacyPackages.x86_64-linux.kdePackages.kate\","
                              "\"originalUrl\":\"flake:nixpkgs\",\"storePaths\":[\"%s/store/" HASH "-firefox-162.0\"]}}}", base);
  /* What nix path-info says, in the layouts of the current Nix, of older ones, and of Lix. */
  static const char *const starts[] = {"{\"info\":{", "{", "["}, *const ends[] = {"},\"version\":2}", "}", "]"};
  static const char *const names[] = {"user-environment", "firefox-162.0", "bind-9.20-host"};
  char *closures[3];
  for (int i = 0; i < 3; i++) {
    char *folder = i ? str_format("%s/store/", base) : str_copy("");
    closures[i] = str_copy(starts[i]);
    for (int j = 0; j < 3; j++) {
      char *path = str_format("%s" HASH "-%s", folder, names[j]);
      char *references = j ? str_copy("") : str_format("\"%s" HASH "-%s\",\"%s" HASH "-%s\"", folder, names[1], folder, names[2]);
      closures[i] = str_format("%s%s%s\"%s\"%s\"deriver\":\"%s" HASH "-bind-9.20.drv\",\"narSize\":%d,\"references\":[%s]}",
                               closures[i], j ? "," : "", i == 2 ? "{\"path\":" : "", path, i == 2 ? "," : ":{", folder,
                               1000 + j, references);
    }
    closures[i] = str_format("%s%s", closures[i], ends[i]);
    /* Undamaged, it is understood: else what follows would test nothing. */
    write_file("answers/nix", closures[i], strlen(closures[i]));
    Closure closure = {0};
    CHECK(closure_load(&(StrList){(char *[]){str_format("%s/store/" HASH "-user-environment", base)}, 1}, &closure));
    CHECK(closure.count == 3);
  }
  for (int i = 0; i < 120; i++) {
    write_damaged("answers/nix", closures[i % 3]);
    write_damaged("answers/nix-instantiate", info);
    write_damaged("answers/nix-store", paths);
    write_damaged("store/" HASH "-user-environment/manifest.json", manifest);
    run_command(command_info, i % 2, "info", "firefox", NULL);
    run_command(command_deps, i % 2, "deps", "firefox", NULL);
    run_command(command_deps_on, i % 2, "deps-on", "bind", NULL);
    run_command(command_path, i % 2, "path", "firefox", NULL);
  }
}

static void test_download(void) {
  static const char json[] =
    "{\"packages\":{\"a.b\":{\"meta\":{\"description\":\"Odd \\\"{}\\\\\\\" text\",\"x\":{\"y\":[{}]}},\"pname\":\"b\","
    "\"version\":\"1\"}, \n\"s.\\\"0.1\\\"\":{\"pname\":\"z\"},\"c\":{\"pname\":\"c\",\"version\":\"\",\"meta\":{}}},\"version\":2}";
  static const char listing[] = "<Prefix>" RELEASE "/</Prefix><Key>x.1fbe61b/y</Key>";
  setenv("NIXQUERY_RELEASES", str_format("file://%s", base), 1);
  for (int i = 0; i < 300; i++) {
    Buffer damaged = damage(json, i % 3 ? strlen(json) : 0);
    if (i % 3 == 0) buffer_add(&damaged, json, strlen(json)); /* damaged below, once it is packed */
    size_t length = BrotliEncoderMaxCompressedSize(damaged.length);
    uint8_t *packed = mem_resize(NULL, length, 1);
    CHECK(BrotliEncoderCompress(5, 22, BROTLI_MODE_TEXT, damaged.length, (const uint8_t *)damaged.text, &length, packed));
    Buffer sent = {0};
    if (i % 3) buffer_add(&sent, packed, length);
    else sent = damage((const char *)packed, length);
    write_file("files/" RELEASE "/packages.json.br", sent.text ? sent.text : "", sent.length);
    if (i % 10) write_file("listing/nixos/26.11/nixos-26.11", listing, strlen(listing));
    else write_damaged("listing/nixos/26.11/nixos-26.11", listing);
    char *rows = NULL, *problem = NULL;
    RemoteStatus status = remote_packages(VERSION, &rows, &problem, &(Progress){0});
    CHECK((rows != NULL) == (status == REMOTE_OK) && (problem != NULL) == (status != REMOTE_OK));
    free(rows);
    free(sent.text);
    free(packed);
    free(damaged.text);
  }
}

static void test_text(void) {
  static const char text[] = "/nix/store/" HASH "-bind-9.20-host naïve \033[2mdim\033[0m *a?b*";
  for (int i = 0; i < 3000; i++) {
    Buffer first = damage(text, strlen(text)), second = damage(text + random_below(40), 12);
    const char *a = first.text, *b = second.text;
    store_name_from_deriver(a, b, &(StoreName){0});
    StoreName name = store_name_parse(a);
    CHECK(strlen(store_output(a, name.pname, name.version)) <= strlen(a));
    store_path_root(a);
    CHECK(ui_width(ui_cut(b, 5)) <= 5);
    match_pattern(a, b);
    match_distance(a, b);
    Entry entry = {a, b, "1", a};
    StrList words = {0};
    list_add(&words, b);
    match_entry(&entry, &words);
    match_similar(&entry, b);
    match_similar_in_set(&entry, b);
    free(first.text);
    free(second.text);
  }
}

int main(void) {
  char made[] = "/tmp/nixquery-damaged-XXXXXX";
  CHECK(mkdtemp(made) != NULL);
  base = realpath(made, NULL);
  fprintf(stderr, "%s\n", base);
  setenv("HOME", base, 1);
  setenv("XDG_CACHE_HOME", str_format("%s/cache", base), 1);
  setenv("NIX_STORE_DIR", str_format("%s/store", base), 1);
  setenv("NIXQUERY_VERSION_FILE", "/nonexistent", 1);
  write_file("store/" HASH "-firefox-162.0/bin/firefox", "", 0);
  CHECK(freopen("/dev/null", "w", stdout) != NULL);

  replace_nix();
  test_text();
  test_cache();
  test_download();
  test_nix();

  CHECK(system(str_format("rm -r '%s'", base)) == 0);
  free(base);
  return TEST_RESULT();
}
