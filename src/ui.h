#ifndef UI_H
#define UI_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
  bool terminal, colour; /* about stdout */
  int width;
} Ui;

Ui ui_start(void);
void ui_error(const char *format, ...); /* "n$: ..." on stderr */
void ui_warn(const char *format, ...);  /* "n$: warning: ..." on stderr */
void ui_note(const char *format, ...);  /* as given, on stderr */
void ui_hint(const Ui *ui, const char *format, ...); /* stderr, only on a terminal */

/* Aligned columns on a terminal; tab-separated fields when piped. */
typedef struct Table Table;
Table *table_new(size_t columns);
void table_add(Table *table, const char *const cells[], const char *detail); /* detail: second line, or NULL */
void table_print(Table *table, const Ui *ui); /* prints and frees */

char *ui_cut(const char *text, int width); /* by characters, ends with "…" if cut */

#endif
