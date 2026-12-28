#ifndef STR_H
#define STR_H

#include <stdbool.h>
#include <stddef.h>

/* Strings and lists. If memory runs out, these print an error and exit(2),
 * so callers never check.
 *
 * Strings, lists and small arrays come from an arena: they stay until the program ends, and must
 * not be freed. What can be large, such as a Buffer, must be freed with free(). */

void *arena_alloc(size_t count, size_t size);
void arena_free(void); /* frees all of it, once, at the end; so that leak checkers find only real leaks */

/* Call it before adding an item to an array from the arena: makes room if the array is full. */
void *array_grow(void *items, size_t count, size_t size);

void *mem_resize(void *memory, size_t count, size_t size); /* like realloc; not for the arena */

/* Growing text, or other data. The text is not in the arena: free it. Always followed by a '\0' once it has any. */
typedef struct {
  char *text;
  size_t length, capacity;
} Buffer;

typedef struct {
  char **items;
  size_t count;
} StrList;

char *str_copy(const char *s);
char *str_format(const char *format, ...) __attribute__((format(printf, 1, 2)));
char *str_next(char **rest, char separator);  /* cuts the next field in place; NULL at the end */
/* Replaces control characters, which could give commands to the terminal, by spaces, except those in keep. */
void str_clean(char *text, const char *keep);
bool str_contains(const char *text, const char *part);  /* ignores ASCII case */
bool str_starts(const char *text, const char *prefix);  /* ignores ASCII case */
bool str_ends(const char *text, const char *end);

void buffer_add(Buffer *buffer, const void *data, size_t length);
/* Adds a field of a row: the text (may be NULL) without control characters, then end. */
void buffer_add_field(Buffer *buffer, const char *text, const char *end);
char *buffer_text(Buffer *buffer); /* never NULL; free it */

void list_add(StrList *list, const char *item);  /* copies item */
bool list_has(const StrList *list, const char *item);
void list_sort(StrList *list);
char *list_join(const StrList *list, const char *separator);
bool list_has_sorted(const StrList *list, const char *item); /* fast, for a sorted list */

#endif
