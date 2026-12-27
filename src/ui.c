#include "ui.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "str.h"

enum { GAP = 3, INDENT = 2, BAR_WIDTH = 30, SPINNER_STEP = 100 /* ms */ };

static bool is_set(const char *variable) {
  const char *value = getenv(variable);
  return value && *value;
}

static int terminal_width(void) {
  const char *columns = getenv("COLUMNS");
  int width = columns ? atoi(columns) : 0;
  if (width > 0) return width;
  struct winsize size;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col > 0) return size.ws_col;
  return 80;
}

Ui ui_start(void) {
  bool terminal = isatty(STDOUT_FILENO) || is_set("NIXQUERY_TTY");
  return (Ui){.terminal = terminal, .colour = terminal && !is_set("NO_COLOR"), .width = terminal_width()};
}

static void print_message(const char *prefix, const char *format, va_list args) {
  fflush(stdout);
  fputs(prefix, stderr);
  vfprintf(stderr, format, args);
  fputc('\n', stderr);
}

void ui_error(const char *format, ...) {
  va_list args;
  va_start(args, format);
  print_message("n$: ", format, args);
  va_end(args);
}

void ui_warn(const char *format, ...) {
  va_list args;
  va_start(args, format);
  print_message("n$: warning: ", format, args);
  va_end(args);
}

void ui_note(const char *format, ...) {
  va_list args;
  va_start(args, format);
  print_message("", format, args);
  va_end(args);
}

void ui_hint(const Ui *ui, const char *format, ...) {
  if (!ui->terminal) return;
  va_list args;
  va_start(args, format);
  print_message("", format, args);
  va_end(args);
}

static bool error_terminal(void) {
  return isatty(STDERR_FILENO) || is_set("NIXQUERY_TTY");
}

Progress progress_start(const char *label) {
  Progress progress = {.label = error_terminal() ? label : NULL, .percent = -1};
  progress_set(&progress, 0);
  return progress;
}

void progress_set(Progress *progress, double done) {
  int percent = done >= 1 ? 100 : done > 0 ? (int)(done * 100) : 0;
  if (!progress->label || percent <= progress->percent) return;
  progress->percent = percent;
  char bar[BAR_WIDTH + 1] = "";
  for (int i = 0; i < BAR_WIDTH; i++) bar[i] = i < percent * BAR_WIDTH / 100 ? '#' : '-';
  fprintf(stderr, "\r[%s] %3d%% %s", bar, percent, progress->label);
}

void progress_end(Progress *progress) {
  if (progress->label && progress->percent >= 0) fputs("\r\033[K", stderr);
  progress->percent = -1;
}

static long now(void) {
  struct timespec time;
  clock_gettime(CLOCK_MONOTONIC, &time);
  return (long)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

Spinner spinner_start(const char *label) {
  Spinner spinner = {.label = error_terminal() ? label : NULL, .started = now(), .shown = -1};
  spinner_tick(&spinner);
  return spinner;
}

void spinner_tick(Spinner *spinner) {
  long passed = now() - spinner->started, step = passed / SPINNER_STEP;
  if (!spinner->label || step == spinner->shown) return;
  spinner->shown = step;
  fprintf(stderr, "\r%c %s %ld s", "|/-\\"[step % 4], spinner->label, passed / 1000);
}

void spinner_end(Spinner *spinner) {
  if (spinner->label && spinner->shown >= 0) fputs("\r\033[K", stderr);
  spinner->shown = -1;
}

/* Whether a byte starts a UTF-8 character, rather than continuing one. */
static bool starts_character(char c) {
  return ((unsigned char)c & 0xC0) != 0x80;
}

int ui_width(const char *text) {
  int count = 0;
  while (*text) {
    if (*text == '\033') { /* a colour code, such as "\033[2m" */
      text += strcspn(text, "m");
      if (*text) text++;
    } else {
      count += starts_character(*text++);
    }
  }
  return count;
}

char *ui_dim(const Ui *ui, const char *text) {
  return ui->colour && *text ? str_format("\033[2m%s\033[0m", text) : str_copy(text);
}

char *ui_cut(const char *text, int width) {
  if (ui_width(text) <= width) return str_copy(text);
  if (width <= 0) return str_copy("");
  const char *end = text;
  for (int seen = 0; *end; end++)
    if (starts_character(*end) && ++seen == width) break;
  return str_format("%.*s…", (int)(end - text), text);
}

char *ui_size(long long bytes) {
  static const char *const units[] = {"KiB", "MiB", "GiB", "TiB"};
  if (bytes < 1024) return str_format("%lld B", bytes);
  double size = (double)bytes / 1024;
  int unit = 0;
  for (; size >= 1023.95 && unit < 3; unit++) size /= 1024;
  return str_format("%.1f %s", size, units[unit]);
}

struct Table {
  size_t columns;
  StrList cells;   /* row after row */
  StrList details; /* one per row */
  bool *has_detail;
  bool *is_heading; /* the text is in details */
};

Table *table_new(size_t columns) {
  Table *table = mem_resize(NULL, 1, sizeof *table);
  *table = (Table){.columns = columns};
  return table;
}

static void add_row(Table *table, const char *const cells[], const char *detail, bool is_heading) {
  size_t row = table->details.count;
  for (size_t i = 0; i < table->columns; i++) list_add(&table->cells, cells ? cells[i] : "");
  list_add(&table->details, detail ? detail : "");
  table->has_detail = mem_resize(table->has_detail, row + 1, sizeof *table->has_detail);
  table->has_detail[row] = detail != NULL;
  table->is_heading = mem_resize(table->is_heading, row + 1, sizeof *table->is_heading);
  table->is_heading[row] = is_heading;
}

void table_add(Table *table, const char *const cells[], const char *detail) {
  add_row(table, cells, detail, false);
}

void table_heading(Table *table, const char *text) {
  add_row(table, NULL, text, true);
}

static void print_piped(const Table *table, size_t row) {
  for (size_t i = 0; i < table->columns; i++)
    printf("%s%s", i ? "\t" : "", table->cells.items[row * table->columns + i]);
  if (table->has_detail[row]) printf("\t%s", table->details.items[row]);
  putchar('\n');
}

static void print_aligned(const Table *table, size_t row, const int *widths, const Ui *ui) {
  if (table->is_heading[row]) {
    printf("%s%s%s%s\n", row ? "\n" : "", ui->colour ? "\033[1;4m" : "", table->details.items[row], ui->colour ? "\033[0m" : "");
    return;
  }
  char *const *cells = &table->cells.items[row * table->columns];
  int spaces = 0; /* printed only if more text follows */
  for (size_t i = 0; i < table->columns; i++) {
    bool bold = ui->colour && i == 0;
    if (*cells[i]) {
      printf("%*s%s%s%s", spaces, "", bold ? "\033[1m" : "", cells[i], bold ? "\033[0m" : "");
      spaces = 0;
    }
    if (widths[i]) spaces += widths[i] - ui_width(cells[i]) + GAP;
  }
  putchar('\n');
  if (!*table->details.items[row]) return;
  char *detail = ui_cut(table->details.items[row], ui->width - INDENT);
  printf("%*s%s%s%s\n", INDENT, "", ui->colour ? "\033[2m" : "", detail, ui->colour ? "\033[0m" : "");
  free(detail);
}

void table_print(Table *table, const Ui *ui) {
  int *widths = mem_resize(NULL, table->columns, sizeof *widths);
  for (size_t i = 0; i < table->columns; i++) widths[i] = 0;
  for (size_t i = 0; ui->terminal && i < table->cells.count; i++) {
    int count = ui_width(table->cells.items[i]);
    int *width = &widths[i % table->columns];
    if (count > *width) *width = count;
  }
  for (size_t row = 0; row < table->details.count; row++) {
    if (ui->terminal) print_aligned(table, row, widths, ui);
    else print_piped(table, row);
  }
  fflush(stdout);
  free(widths);
  list_free(&table->cells);
  list_free(&table->details);
  free(table->has_detail);
  free(table->is_heading);
  free(table);
}
