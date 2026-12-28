#ifndef UI_H
#define UI_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
  bool terminal, colour; /* about stdout */
  int width;
} Ui;

Ui ui_start(void);
/* "n$: ..." on stderr */
void ui_error(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* "n$: warning: ..." on stderr */
void ui_warn(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* as given, on stderr */
void ui_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* stderr, only on a terminal */
void ui_hint(const Ui *ui, const char *format, ...) __attribute__((format(printf, 2, 3)));

/* A progress bar on stderr, only on a terminal. It is erased at the end. */
typedef struct {
  const char *label; /* NULL: not on a terminal */
  int percent;       /* as shown; -1 if nothing is */
} Progress;
Progress progress_start(const char *label);
void progress_set(Progress *progress, double done); /* 0 to 1; never goes back */
void progress_end(Progress *progress); /* also before a message; progress_set shows it again */

/* The same for work that cannot say how far it is: shows how long it has taken. */
typedef struct {
  const char *label; /* NULL: not on a terminal */
  long started;      /* in milliseconds */
  long shown;        /* the step of the animation; -1 if nothing is shown */
} Spinner;
Spinner spinner_start(const char *label);
void spinner_tick(Spinner *spinner); /* call it often */
void spinner_end(Spinner *spinner);  /* also before a message */

/* Aligned columns on a terminal; tab-separated fields when piped. */
typedef struct Table Table;
Table *table_new(size_t columns);
void table_add(Table *table, const char *const cells[], const char *detail); /* detail: second line, or NULL */
void table_heading(Table *table, const char *text); /* above the rows added next; for a terminal */
void table_print(const Table *table, const Ui *ui);

char *ui_size(long long bytes); /* such as "4.9 MiB" */
char *ui_dim(const Ui *ui, const char *text); /* less bright, if colour is used */
int ui_width(const char *text);            /* in characters, without colour codes */
char *ui_cut(const char *text, int width); /* by characters, ends with "…" if cut */

#endif
