#ifndef TEST_H
#define TEST_H

#include <stdio.h>
#include <string.h>

#include "str.h"

static int test_failures;

#define CHECK(cond) \
  ((cond) ? (void)0 \
          : (void)(test_failures++, fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #cond)))

#define CHECK_STR(actual, expected) check_str(__FILE__, __LINE__, (actual), (expected))

static inline void check_str(const char *file, int line, const char *actual, const char *expected) {
  if (actual && strcmp(actual, expected) == 0) return;
  test_failures++;
  fprintf(stderr, "%s:%d: got \"%s\", expected \"%s\"\n", file, line, actual ? actual : "(null)", expected);
}

#define TEST_RESULT() (arena_free(), test_failures ? 1 : 0)

#endif
