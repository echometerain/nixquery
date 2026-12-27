#include "ui.h"

#include <stdlib.h>
#include <unistd.h>

#include "test.h"

static void check_cut(const char *text, int width, const char *expected) {
  char *cut = ui_cut(text, width);
  CHECK_STR(cut, expected);
  free(cut);
}

/* Prints a table into a file in place of stdout and compares it. */
static void check_table(Ui ui, const char *expected) {
  Table *table = table_new(3);
  table_add(table, (const char *[]){"naïve", "1.0", "manual"}, "A long description");
  table_add(table, (const char *[]){"jq", "1.8.2", ""}, "Short");
  table_add(table, (const char *[]){"x", "", ""}, NULL);

  fflush(stdout);
  int saved = dup(STDOUT_FILENO);
  FILE *file = tmpfile();
  dup2(fileno(file), STDOUT_FILENO);
  table_print(table, &ui);
  fflush(stdout);
  dup2(saved, STDOUT_FILENO);
  close(saved);

  char actual[1000];
  rewind(file);
  actual[fread(actual, 1, sizeof actual - 1, file)] = '\0';
  fclose(file);
  CHECK_STR(actual, expected);
}

/* Shows a spinner that started some time ago, with stderr going to a file, and compares it. */
static void check_spinner(long age, const char *expected) {
  fflush(stderr);
  int saved = dup(STDERR_FILENO);
  FILE *file = tmpfile();
  dup2(fileno(file), STDERR_FILENO);
  Spinner spinner = spinner_start("Waiting…");
  spinner.started -= age;
  spinner_tick(&spinner);
  spinner_tick(&spinner); /* too soon to show anything new */
  spinner_end(&spinner);
  fflush(stderr);
  dup2(saved, STDERR_FILENO);
  close(saved);

  char actual[1000];
  rewind(file);
  actual[fread(actual, 1, sizeof actual - 1, file)] = '\0';
  fclose(file);
  CHECK_STR(actual, expected);
}

static void check_size(long long bytes, const char *expected) {
  char *size = ui_size(bytes);
  CHECK_STR(size, expected);
  free(size);
}

int main(void) {
  char *dimmed = ui_dim(&(Ui){.terminal = true, .colour = true}, "1.0"), *plain = ui_dim(&(Ui){.terminal = true}, "1.0");
  CHECK_STR(dimmed, "\033[2m1.0\033[0m");
  CHECK_STR(plain, "1.0");
  CHECK(ui_width(dimmed) == 3 && ui_width("naïve") == 5);
  free(dimmed);
  free(plain);

  check_size(0, "0 B");
  check_size(1023, "1023 B");
  check_size(1024, "1.0 KiB");
  check_size(1048575, "1.0 MiB");
  check_size(5LL << 30, "5.0 GiB");

  check_cut("naïve café", 6, "naïve…");
  check_cut("naïve café", 10, "naïve café");
  check_cut("naïve café", 9, "naïve ca…");
  check_cut("日本語", 2, "日…");
  check_cut("abc", 1, "…");
  check_cut("abc", 0, "");
  check_cut("", 5, "");

  check_table((Ui){.terminal = true, .width = 12},
              "naïve   1.0     manual\n  A long de…\njq      1.8.2\n  Short\nx\n");
  check_table((Ui){.terminal = false, .width = 12},
              "naïve\t1.0\tmanual\tA long description\njq\t1.8.2\t\tShort\nx\t\t\n");

  unsetenv("NIXQUERY_TTY");
  check_spinner(2100, "");
  setenv("NIXQUERY_TTY", "1", 1);
  check_spinner(2110, "\r| Waiting… 0 s\r/ Waiting… 2 s\r\033[K");
  setenv("COLUMNS", "33", 1);
  unsetenv("NO_COLOR");
  Ui ui = ui_start();
  CHECK(ui.terminal && ui.colour && ui.width == 33);
  setenv("NO_COLOR", "1", 1);
  CHECK(!ui_start().colour);
  return TEST_RESULT();
}
