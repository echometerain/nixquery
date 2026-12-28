#include "rows.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* When rows are merged, the first of these is kept. */
static const char *const row_marks[] = {"manual", "automatic", IN_PROFILE, "", DEPENDENCY};

Row *rows_add(Rows *rows, const char *name, const char *version, const char *mark) {
  rows->items = array_grow(rows->items, rows->count, sizeof *rows->items);
  Row *row = &rows->items[rows->count++];
  *row = (Row){.name = str_copy(name), .version = str_copy(version), .mark = mark};
  return row;
}

static int mark_order(const char *mark) {
  int i = 0;
  while (strcmp(row_marks[i], mark) != 0) i++;
  return i;
}

int compare_names(const char *a, const char *b) {
  int order = strcasecmp(a, b);
  return order ? order : strcmp(a, b);
}

int compare_rows(const void *a, const void *b) {
  const Row *x = a, *y = b;
  int order = compare_names(x->name, y->name);
  if (!order) order = strcmp(x->version, y->version);
  return order ? order : mark_order(x->mark) - mark_order(y->mark);
}

void rows_merge(Rows *rows) {
  if (rows->count) qsort(rows->items, rows->count, sizeof *rows->items, compare_rows);
  size_t count = 0;
  for (size_t i = 0; i < rows->count; i++) {
    Row *row = &rows->items[i], *last = count ? &rows->items[count - 1] : NULL;
    if (!last || strcmp(row->name, last->name) != 0 || strcmp(row->version, last->version) != 0) {
      rows->items[count++] = *row;
      continue;
    }
    last->hidden = last->hidden && row->hidden;
    for (size_t j = 0; j < row->outputs.count; j++)
      if (!list_has(&last->outputs, row->outputs.items[j])) list_add(&last->outputs, row->outputs.items[j]);
    /* A package keeps its own size, whatever else of it is also a dependency. */
    if ((strcmp(row->mark, DEPENDENCY) == 0) == (strcmp(last->mark, DEPENDENCY) == 0)) last->size += row->size;
  }
  rows->count = count;
}

/* The row's outputs, such as "bin, lib"; "" if it is only the main one. */
static const char *join_outputs(Row *row, const char *separator) {
  const char *text = "";
  if (row->outputs.count == 1 && strcmp(row->outputs.items[0], "out") == 0) return text;
  list_sort(&row->outputs);
  for (size_t i = 0; i < row->outputs.count; i++)
    text = str_format("%s%s%s", text, i ? separator : "", row->outputs.items[i]);
  return text;
}

const char *version_with_outputs(Row *row) {
  const char *outputs = join_outputs(row, ", ");
  return *outputs ? str_format("%s (%s)", row->version, outputs) : row->version;
}

void rows_print(Rows *rows, const Ui *ui) {
  rows_merge(rows);
  bool terminal = ui->terminal;
  Table *table = table_new(terminal ? 3 : 4);
  for (size_t i = 0; i < rows->count; i++) {
    Row *row = &rows->items[i];
    const char *version = terminal ? version_with_outputs(row) : row->version;
    const char *mark = terminal && strcmp(row->mark, IN_PROFILE) == 0 ? "[in profile]" : row->mark;
    table_add(table, (const char *[]){row->name, version, mark, join_outputs(row, ",")}, NULL);
  }
  table_print(table, ui);
}
