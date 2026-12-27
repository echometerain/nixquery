#include "str.h"

#include <ctype.h>
#include <stdarg.h>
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

char *str_copy(const char *s) {
  size_t size = strlen(s) + 1;
  return memcpy(mem_resize(NULL, size, 1), s, size);
}

char *str_format(const char *format, ...) {
  va_list args, again;
  va_start(args, format);
  va_copy(again, args);
  int length = vsnprintf(NULL, 0, format, args);
  va_end(args);
  char *text = mem_resize(NULL, (size_t)length + 1, 1);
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

void buffer_add(Buffer *buffer, const void *data, size_t length) {
  if (buffer->length + length >= buffer->capacity) {
    buffer->capacity = 2 * (buffer->length + length) + 64;
    buffer->text = mem_resize(buffer->text, buffer->capacity, 1);
  }
  if (length) memcpy(buffer->text + buffer->length, data, length);
  buffer->length += length;
  buffer->text[buffer->length] = '\0';
}

char *buffer_text(Buffer *buffer) {
  char *text = buffer->text ? buffer->text : str_copy("");
  *buffer = (Buffer){0};
  return text;
}

void list_add(StrList *list, const char *item) {
  /* Grow at 0, 8, 16, 32... items, so no capacity field is needed. */
  size_t n = list->count;
  if (n == 0 || (n >= 8 && (n & (n - 1)) == 0))
    list->items = mem_resize(list->items, n ? n * 2 : 8, sizeof *list->items);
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

bool list_has_sorted(const StrList *list, const char *item) {
  return list->count && bsearch(&item, list->items, list->count, sizeof *list->items, compare_items);
}

void list_free(StrList *list) {
  for (size_t i = 0; i < list->count; i++) free(list->items[i]);
  free(list->items);
  *list = (StrList){0};
}
