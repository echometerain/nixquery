/* TIOCGWINSZ is not in POSIX, but every supported system has it. */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#else
#define _DEFAULT_SOURCE
#endif

#include "ui.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "str.h"

enum { GAP = 3, INDENT = 2 };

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

/* Whether a byte starts a UTF-8 character, rather than continuing one. */
static bool starts_character(char c) {
  return ((unsigned char)c & 0xC0) != 0x80;
}

static int character_count(const char *text) {
  int count = 0;
  for (; *text; text++) count += starts_character(*text);
  return count;
}

char *ui_cut(const char *text, int width) {
  if (character_count(text) <= width) return str_copy(text);
  if (width <= 0) return str_copy("");
  const char *end = text;
  for (int seen = 0; *end; end++)
    if (starts_character(*end) && ++seen == width) break;
  return str_format("%.*s…", (int)(end - text), text);
}

struct Table {
  size_t columns;
  StrList cells;   /* row after row */
  StrList details; /* one per row */
  bool *has_detail;
};

Table *table_new(size_t columns) {
  Table *table = mem_resize(NULL, 1, sizeof *table);
  *table = (Table){.columns = columns};
  return table;
}

void table_add(Table *table, const char *const cells[], const char *detail) {
  size_t row = table->details.count;
  for (size_t i = 0; i < table->columns; i++) list_add(&table->cells, cells[i]);
  list_add(&table->details, detail ? detail : "");
  table->has_detail = mem_resize(table->has_detail, row + 1, sizeof *table->has_detail);
  table->has_detail[row] = detail != NULL;
}

static void print_piped(const Table *table, size_t row) {
  for (size_t i = 0; i < table->columns; i++)
    printf("%s%s", i ? "\t" : "", table->cells.items[row * table->columns + i]);
  if (table->has_detail[row]) printf("\t%s", table->details.items[row]);
  putchar('\n');
}

static void print_aligned(const Table *table, size_t row, const int *widths, const Ui *ui) {
  char *const *cells = &table->cells.items[row * table->columns];
  int spaces = 0; /* printed only if more text follows */
  for (size_t i = 0; i < table->columns; i++) {
    bool bold = ui->colour && i == 0;
    if (*cells[i]) {
      printf("%*s%s%s%s", spaces, "", bold ? "\033[1m" : "", cells[i], bold ? "\033[0m" : "");
      spaces = 0;
    }
    if (widths[i]) spaces += widths[i] - character_count(cells[i]) + GAP;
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
    int count = character_count(table->cells.items[i]);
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
  free(table);
}
