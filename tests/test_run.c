#include "run.h"

#include <stdlib.h>

#include "str.h"
#include "test.h"

static RunResult shell(const char *script) {
  return run((char *[]){"sh", "-c", (char *)script, NULL});
}

static void add_line(const char *line, void *context) {
  buffer_add(context, line, strlen(line));
  buffer_add(context, "|", 1);
}

static void count_tick(void *context) {
  ++*(int *)context;
}

int main(void) {
  RunResult r = shell("echo out; echo problem >&2; exit 3");
  CHECK(r.status == 3);
  CHECK_STR(r.out, "out\n");
  CHECK_STR(r.error, "problem\n");
  run_result_free(&r);

  r = shell("head -c 1048576 /dev/zero | tr '\\0' a >&2 & head -c 1048576 /dev/zero | tr '\\0' b; wait");
  CHECK(r.status == 0 && strlen(r.out) == 1048576 && strlen(r.error) == 1048576);
  run_result_free(&r);

  /* Lines are passed on whole, however they are written. */
  Buffer lines = {0};
  r = run_watched((char *[]){"sh", "-c", "printf 'one\\ntw' >&2; sleep 0.1; printf 'o\\n\\nrest' >&2", NULL},
                  &(Watcher){.line = add_line, .context = &lines});
  CHECK_STR(lines.text, "one|two||");
  CHECK_STR(r.error, "one\ntwo\n\nrest");
  free(lines.text);
  run_result_free(&r);

  /* A silent program does not stop the ticks. */
  int ticks = 0;
  r = run_watched((char *[]){"sleep", "0.55", NULL}, &(Watcher){.tick = count_tick, .context = &ticks});
  CHECK(r.status == 0 && ticks >= 2 && ticks <= 8);
  run_result_free(&r);

  /* Programs must not wait for the user's input. */
  r = shell("read line; echo \"got:$line\"");
  CHECK_STR(r.out, "got:\n");
  run_result_free(&r);

  r = run((char *[]){"/nonexistent/program", NULL});
  CHECK(r.status == 127);
  char *message = run_nix_error(&r);
  CHECK_STR(message, "Nix was not found; is it installed and on your PATH?");
  free(message);
  run_result_free(&r);

  r = shell("printf 'error: first\\nerror:\\n  … while x\\n  error: the cause\\n' >&2; exit 1");
  message = run_nix_error(&r);
  CHECK_STR(message, "the cause");
  free(message);
  run_result_free(&r);

  setenv("PATH", "/nonexistent", 1);
  char *error = NULL;
  CHECK(run_nix_file("info.nix", NULL, 0, &error) == NULL);
  CHECK_STR(error, "Nix was not found; is it installed and on your PATH?");
  free(error);
  return TEST_RESULT();
}
