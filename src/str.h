#ifndef STR_H
#define STR_H

#include <stdbool.h>
#include <stddef.h>

/* Strings and lists. If memory runs out, these print an error and exit(2),
 * so callers never check. */

/* Growing text, or other data. Always followed by a '\0' once it has any. */
typedef struct {
  char *text;
  size_t length, capacity;
} Buffer;

typedef struct {
  char **items;
  size_t count;
} StrList;

void *mem_resize(void *memory, size_t count, size_t size); /* NULL memory allocates */

char *str_copy(const char *s);
char *str_format(const char *format, ...);
char *str_next(char **rest, char separator);  /* cuts the next field in place; NULL at the end */
bool str_contains(const char *text, const char *part);  /* ignores ASCII case */
bool str_starts(const char *text, const char *prefix);  /* ignores ASCII case */

void buffer_add(Buffer *buffer, const void *data, size_t length);
char *buffer_text(Buffer *buffer); /* never NULL; now belongs to the caller */

void list_add(StrList *list, const char *item);  /* copies item */
bool list_has(const StrList *list, const char *item);
void list_sort(StrList *list);
bool list_has_sorted(const StrList *list, const char *item); /* fast, for a sorted list */
void list_free(StrList *list);

#endif
