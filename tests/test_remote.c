#include "remote.h"

#include <brotli/encode.h>
#include <stdlib.h>
#include <unistd.h>

#include "config.h"
#include "files.h"
#include "str.h"
#include "test.h"

#define VERSION "26.11.20261220.1fbe61b"
#define RELEASE "nixos/26.11/nixos-26.11.3221.1fbe61b5b277"
static char *base;

static void write_file(const char *name, const void *data, size_t length) {
  char *path = str_format("%s/%s", base, name), *folder = str_copy(path);
  *strrchr(folder, '/') = '\0';
  CHECK(folder_create(folder));
  FILE *file = fopen(path, "w");
  CHECK(file && fwrite(data, 1, length, file) == length);
  if (file) fclose(file);
}

static void publish(const char *json, size_t cut) {
  size_t length = BrotliEncoderMaxCompressedSize(strlen(json));
  uint8_t *packed = mem_resize(NULL, length, 1);
  CHECK(BrotliEncoderCompress(5, 22, BROTLI_MODE_TEXT, strlen(json), (const uint8_t *)json, &length, packed));
  write_file("files/" RELEASE "/packages.json.br", packed, length - cut);
  free(packed);
}

static void check(RemoteStatus expected, const char *version, const char *expected_rows) {
  char *rows = NULL, *problem = NULL;
  CHECK(remote_packages(version, &rows, &problem, &(Progress){0}) == expected);
  if (expected == REMOTE_OK && expected_rows) CHECK_STR(rows, expected_rows);
  CHECK((rows != NULL) == (expected == REMOTE_OK));
  CHECK((problem != NULL) == (expected != REMOTE_OK));
  free(rows);
}

static void write_listing(const char *place, const char *text) {
  char *name = str_format("listing/%s", place);
  write_file(name, text, strlen(text));
}

int main(void) {
  CHECK_STR(remote_revision(VERSION), "1fbe61b");
  CHECK_STR(remote_revision("26.11.3221.1fbe61b5b277"), "1fbe61b5b277");
  CHECK_STR(remote_revision("26.11pre1129576.58d0d3e9d527"), "58d0d3e9d527");
  CHECK(!remote_revision("26.11pre-git") && !remote_revision("26.11.20261220.dirty") && !remote_revision("26.11"));

  char made[] = "/tmp/nixquery-remote-XXXXXX";
  CHECK(mkdtemp(made) != NULL);
  base = realpath(made, NULL);
  char *address = str_format("file://%s", base);
  setenv("NIXQUERY_RELEASES", address, 1);
  check(REMOTE_FAILED, VERSION, NULL); /* no listing: as when offline */

  write_listing("nixos/26.11/nixos-26.11",
                "<Prefix>nixos/26.11/nixos-26.11.1.1fbe61aaaaaa/</Prefix>"
                "<Prefix>" RELEASE "/</Prefix><Key>x.1fbe61b/y</Key>");
  write_listing("nixos/unstable/nixos-26.11pre",
                "<Prefix>nixos/unstable/nixos-26.11pre5.abcdef0123/</Prefix>");
  write_listing("nixos/26.11-small/nixos-26.11", "");
  write_listing("nixos/unstable-small/nixos-26.11pre", "");
  write_listing("nixpkgs/nixpkgs-26.11pre", "");

  publish("{\"packages\":{\"a.b\":{\"meta\":{\"description\":\"Odd \\\"{}\\\\\\\" text,\\n\\ttabs\",\"x\":{\"y\":[{}]}},"
          "\"pname\":\"b\",\"version\":\"1\"}, \n\"s.\\\"0.1\\\"\":{\"pname\":\"z\"},\"c\":{\"pname\":\"c\",\"version\":\"\",\"meta\":{}}},\"version\":2}", 0);
  check(REMOTE_OK, VERSION, "a.b\tb\t1\tOdd \"{}\\\" text,  tabs\ns.0.1\tz\t\t\nc\tc\t\t\n");
  check(REMOTE_NOT_PUBLISHED, "26.11.20261220.7777777", NULL);
  check(REMOTE_FAILED, "26.11pre5.abcdef0123", NULL); /* found, but its list cannot be read */

  /* Codes that would control the terminal, also in the two bytes that UTF-8 has for some. */
  publish("{\"packages\":{\"a\\u001b[1m\":{\"pname\":\"b\\u0007\",\"version\":\"1\\u007f\","
          "\"meta\":{\"description\":\"\\u001b]0;x\\u0007 \\u009b31m na\\u00efve \\u4e2d\"}}}}", 0);
  check(REMOTE_OK, VERSION, "a [1m\tb \t1 \t ]0;x    31m na\u00efve \u4e2d\n");

  /* Larger than what is unpacked at once, so packages are cut anywhere. */
  Buffer json = {0}, rows = {0};
  buffer_add(&json, "{\"packages\":{", 13);
  for (int i = 0; i < 5000; i++) {
    char *package = str_format("%s\"p%d\":{\"pname\":\"n%d\",\"version\":\"%d\",\"meta\":{\"description\":\"{%d\\\\\"}}",
                               i ? "," : "", i, i, i, i);
    char *row = str_format("p%d\tn%d\t%d\t{%d\\\n", i, i, i, i);
    buffer_add(&json, package, strlen(package));
    buffer_add(&rows, row, strlen(row));
  }
  buffer_add(&json, "},\"version\":2}", 14);
  publish(json.text, 0);
  check(REMOTE_OK, VERSION, rows.text);
  publish(json.text, 100); /* cut short */
  check(REMOTE_FAILED, VERSION, NULL);
  publish("{\"packages\":{}}", 0);
  check(REMOTE_FAILED, VERSION, NULL);
  publish("<html>}}}}", 0);
  check(REMOTE_FAILED, VERSION, NULL);
  free(json.text);
  free(rows.text);

  char *command = str_format("rm -r '%s'", base);
  CHECK(system(command) == 0);
  free(base);
  return TEST_RESULT();
}
