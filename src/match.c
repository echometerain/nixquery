#include "match.h"

#include <ctype.h>
#include <fnmatch.h>
#include <stdlib.h>
#include <string.h>

/* "emacsPackages.ben" is the set "emacsPackages" (set_length letters) and the
 * name "ben". Without a '.' or '#' there is no set and name is everything. */
typedef struct {
  const char *text, *name;
  size_t set_length;
  char separator; /* '.', '#', or '\0' */
} Split;

static Split split(const char *text) {
  const char *last = NULL;
  for (const char *c = text; *c; c++)
    if (*c == '.' || *c == '#') last = c;
  if (!last) return (Split){.text = text, .name = text};
  return (Split){text, last + 1, (size_t)(last - text), *last};
}

const char *entry_own_name(const Entry *entry) {
  return split(entry->attr).name;
}

bool entry_top_level(const Entry *entry) {
  return split(entry->attr).separator == '\0';
}

bool attr_is_better(const char *a, const char *b) {
  size_t a_length = strlen(a), b_length = strlen(b);
  return a_length != b_length ? a_length < b_length : strcmp(a, b) < 0;
}

static Rank rank_name(const char *name, const char *word) {
  if (str_starts(name, word)) return name[strlen(word)] == '\0' ? EXACT : PREFIX;
  return str_contains(name, word) ? CONTAINS : NO_MATCH;
}

static Rank better(Rank a, Rank b) {
  if (a == NO_MATCH) return b;
  if (b == NO_MATCH) return a;
  return a < b ? a : b;
}

static bool same_set(const Split *a, const Split *b) {
  if (a->separator != b->separator || a->set_length != b->set_length) return false;
  for (size_t i = 0; i < a->set_length; i++)
    if (tolower((unsigned char)a->text[i]) != tolower((unsigned char)b->text[i])) return false;
  return true;
}

static Rank match_word(const Entry *entry, const char *word) {
  Split attr = split(entry->attr), wanted = split(word);
  if (wanted.separator && same_set(&attr, &wanted)) return rank_name(attr.name, wanted.name);

  Rank rank = rank_name(attr.name, word);
  if (attr.separator == '.') return rank;
  /* Inside a set pname is not a name: perlPackages puts "perl5" in all of them. */
  if (attr.separator == '\0') rank = better(rank, rank_name(entry->pname, word));
  if (rank == NO_MATCH && str_contains(entry->description, word)) rank = DESCRIPTION;
  /* A word such as "python3.14" that names no set comes last. */
  return rank != NO_MATCH && wanted.separator ? DESCRIPTION : rank;
}

Rank match_entry(const Entry *entry, const StrList *words) {
  Rank worst = NO_MATCH;
  for (size_t i = 0; i < words->count; i++) {
    Rank rank = match_word(entry, words->items[i]);
    if (rank == NO_MATCH) return NO_MATCH;
    if (rank > worst) worst = rank;
  }
  return worst;
}

static int min(int a, int b) {
  return a < b ? a : b;
}

/* Optimal string alignment, keeping the last three rows of the table. */
static int distance(const char *a, size_t a_length, const char *b, size_t b_length) {
  size_t width = b_length + 1;
  int *rows = mem_resize(NULL, 3 * width, sizeof *rows);
  int *before = rows, *previous = rows + width, *current = rows + 2 * width;
  for (size_t j = 0; j < width; j++) current[j] = (int)j;
  for (size_t i = 1; i <= a_length; i++) {
    int *oldest = before;
    before = previous;
    previous = current;
    current = oldest;
    current[0] = (int)i;
    for (size_t j = 1; j <= b_length; j++) {
      int x = tolower((unsigned char)a[i - 1]), y = tolower((unsigned char)b[j - 1]);
      current[j] = min(min(previous[j], current[j - 1]) + 1, previous[j - 1] + (x != y));
      if (i > 1 && j > 1 && x == tolower((unsigned char)b[j - 2]) && y == tolower((unsigned char)a[i - 2]))
        current[j] = min(current[j], before[j - 2] + 1);
    }
  }
  int result = current[b_length];
  free(rows);
  return result;
}

int match_distance(const char *a, const char *b) {
  return distance(a, strlen(a), b, strlen(b));
}

/* The edits between a typed word and a name, or -1 if there are too many. */
static int edits(const char *word, size_t word_length, const char *name, size_t name_length) {
  size_t allowed = word_length < 4 ? 0 : word_length < 8 ? 1 : 2;
  size_t gap = word_length > name_length ? word_length - name_length : name_length - word_length;
  if (gap > allowed) return -1;
  int found = distance(word, word_length, name, name_length);
  return found <= (int)allowed ? found : -1;
}

int match_similar(const Entry *entry, const char *word) {
  Split attr = split(entry->attr), wanted = split(word);
  size_t length = strlen(wanted.name);
  if (wanted.separator) {
    if (attr.separator != wanted.separator) return -1;
    int set = edits(word, wanted.set_length, entry->attr, attr.set_length);
    if (set < 0) return -1;
    /* The name may be typed only in part, as in a search. */
    int name = edits(wanted.name, length, attr.name, strnlen(attr.name, length));
    return name < 0 ? -1 : set + name;
  }
  if (attr.separator == '.') return -1;
  /* Not pname: many variants share it, such as firefox and firefox-beta. */
  return edits(word, length, attr.name, strlen(attr.name));
}

bool match_pattern(const char *name, const char *pattern) {
  if (!strpbrk(pattern, "*?")) return str_contains(name, pattern);
  char *lower_name = str_copy(name);
  for (char *c = lower_name; *c; c++) *c = (char)tolower((unsigned char)*c);
  /* Only * and ? are special: escape what else fnmatch would interpret. */
  char *glob = mem_resize(NULL, 2 * strlen(pattern) + 1, 1);
  char *out = glob;
  for (const char *c = pattern; *c; c++) {
    if (strchr("[]\\", *c)) *out++ = '\\';
    *out++ = (char)tolower((unsigned char)*c);
  }
  *out = '\0';
  bool matches = fnmatch(glob, lower_name, 0) == 0;
  free(glob);
  free(lower_name);
  return matches;
}
