#include "str.h"

#include <ctype.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *mem_resize(void *memory, size_t count, size_t size) {
  void *result = size && count > SIZE_MAX / size ? NULL : realloc(memory, count * size + 1);
  if (!result) {
    fputs("n$: out of memory\n", stderr);
    exit(2);
  }
  return result;
}

/* Each allocation is a block of its own, so that AddressSanitizer sees writes past its end. */
typedef struct Block {
  struct Block *next;
  max_align_t data[];
} Block;

static Block *blocks;

void *arena_alloc(size_t count, size_t size) {
  enum { HEADER = sizeof(Block) };
  size_t length = count > SIZE_MAX / 2 / size ? SIZE_MAX / 2 : count * size; /* that much always fails */
  Block *block = mem_resize(NULL, HEADER + length, 1);
  block->next = blocks;
  blocks = block;
  return block->data;
}

void arena_free(void) {
  for (Block *next; blocks; blocks = next) {
    next = blocks->next;
    free(blocks);
  }
}

void *array_grow(void *items, size_t count, size_t size) {
  /* Arrays grow at 0, 8, 16, 32... items, so no capacity field is needed. */
  if (count && (count < 8 || (count & (count - 1)) != 0)) return items;
  void *longer = arena_alloc(count ? count * 2 : 8, size);
  return count ? memcpy(longer, items, count * size) : longer;
}

char *str_copy(const char *s) {
  size_t size = strlen(s) + 1;
  return memcpy(arena_alloc(size, 1), s, size);
}

char *str_format(const char *format, ...) {
  va_list args, again;
  va_start(args, format);
  va_copy(again, args);
  int length = vsnprintf(NULL, 0, format, args);
  va_end(args);
  char *text = arena_alloc((size_t)length + 1, 1);
  vsnprintf(text, (size_t)length + 1, format, again);
  va_end(again);
  return text;
}

char *str_next(char **rest, char separator) {
  char *field = *rest;
  if (!field) return NULL;
  char *end = strchr(field, separator);
  if (end) *end++ = '\0';
  *rest = end;
  return field;
}

void str_clean(char *text, const char *keep) {
  for (unsigned char *c = (unsigned char *)text; *c; c++) {
    /* U+0080 to U+009F are control characters too: two bytes in UTF-8. */
    bool two_bytes = c[0] == 0xC2 && c[1] >= 0x80 && c[1] <= 0x9F;
    if (!two_bytes && ((*c >= ' ' && *c != 0x7F) || strchr(keep, *c))) continue;
    *c = ' ';
    if (two_bytes) *++c = ' ';
  }
}

static int lower(char c) {
  return tolower((unsigned char)c);
}

bool str_starts(const char *text, const char *prefix) {
  while (*prefix)
    if (lower(*text++) != lower(*prefix++)) return false;
  return true;
}

bool str_contains(const char *text, const char *part) {
  do {
    if (str_starts(text, part)) return true;
  } while (*text++);
  return false;
}

bool str_ends(const char *text, const char *end) {
  size_t length = strlen(text), end_length = strlen(end);
  return length >= end_length && strcmp(text + length - end_length, end) == 0;
}

void buffer_add(Buffer *buffer, const void *data, size_t length) {
  if (buffer->length + length >= buffer->capacity) {
    buffer->capacity = 2 * (buffer->length + length) + 64;
    buffer->text = mem_resize(buffer->text, buffer->capacity, 1);
  }
  if (length) memcpy(buffer->text + buffer->length, data, length);
  buffer->length += length;
  buffer->text[buffer->length] = '\0';
}

void buffer_add_field(Buffer *buffer, const char *text, const char *end) {
  size_t start = buffer->length;
  buffer_add(buffer, text ? text : "", text ? strlen(text) : 0);
  str_clean(buffer->text + start, "");
  buffer_add(buffer, end, strlen(end));
}

char *buffer_text(Buffer *buffer) {
  if (!buffer->text) buffer_add(buffer, "", 0);
  char *text = buffer->text;
  *buffer = (Buffer){0};
  return text;
}

void list_add(StrList *list, const char *item) {
  list->items = array_grow(list->items, list->count, sizeof *list->items);
  list->items[list->count++] = str_copy(item);
}

bool list_has(const StrList *list, const char *item) {
  for (size_t i = 0; i < list->count; i++)
    if (strcmp(list->items[i], item) == 0) return true;
  return false;
}

static int compare_items(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

void list_sort(StrList *list) {
  if (list->count) qsort(list->items, list->count, sizeof *list->items, compare_items);
}

char *list_join(const StrList *list, const char *separator) {
  char *text = str_copy("");
  for (size_t i = 0; i < list->count; i++) text = str_format("%s%s%s", text, i ? separator : "", list->items[i]);
  return text;
}

bool list_has_sorted(const StrList *list, const char *item) {
  return list->count && bsearch(&item, list->items, list->count, sizeof *list->items, compare_items);
}
