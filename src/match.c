#include "match.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* "emacsPackages.ben" is the set "emacsPackages" (set_length letters) and the
 * name "ben". Without a '.' or '#' there is no set and name is everything. After a
 * '#' all is the name, as flake inputs have no sets. */
typedef struct {
  const char *text, *name;
  size_t set_length;
  char separator; /* '.', '#', or '\0' */
} Split;

static Split split(const char *text) {
  const char *last = strchr(text, '#');
  if (!last) last = strrchr(text, '.');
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

static bool has_wildcard(const char *word) {
  return strpbrk(word, "*?") != NULL;
}

/* Whether all of text matches a pattern with * and ?, ignoring case. */
static bool glob(const char *text, size_t text_length, const char *pattern, size_t pattern_length) {
  size_t t = 0, p = 0, star = pattern_length, star_t = 0; /* the last *, and where what follows it was tried */
  while (t < text_length) {
    if (p < pattern_length && pattern[p] == '*') {
      star = p++;
      star_t = t;
    } else if (p < pattern_length &&
               (pattern[p] == '?' || tolower((unsigned char)pattern[p]) == tolower((unsigned char)text[t]))) {
      p++;
      t++;
    } else if (star < pattern_length) {
      p = star + 1;
      t = ++star_t;
    } else {
      return false;
    }
  }
  while (p < pattern_length && pattern[p] == '*') p++;
  return p == pattern_length;
}

static Rank rank_name(const char *name, const char *word) {
  if (has_wildcard(word)) return match_pattern(name, word) ? CONTAINS : NO_MATCH;
  if (str_starts(name, word)) return name[strlen(word)] == '\0' ? EXACT : PREFIX;
  return str_contains(name, word) ? CONTAINS : NO_MATCH;
}

static Rank better(Rank a, Rank b) {
  if (a == NO_MATCH) return b;
  if (b == NO_MATCH) return a;
  return a < b ? a : b;
}

/* The wanted set may have wildcards too: "python3*Packages.requests". */
static bool same_set(const Split *attr, const Split *wanted) {
  return attr->separator == wanted->separator &&
         glob(attr->text, attr->set_length, wanted->text, wanted->set_length);
}

/* Whether the attribute is in a set and ends with this word: "http_parser.rb" is a name with
 * a dot, in rubyPackages. */
static bool is_dotted_name(const Split *attr, const char *word) {
  size_t length = strlen(attr->text), word_length = strlen(word);
  return attr->separator == '.' && length > word_length && attr->text[length - word_length - 1] == '.' &&
         str_starts(attr->text + length - word_length, word);
}

static Rank match_word(const Entry *entry, const char *word) {
  Split attr = split(entry->attr), wanted = split(word);
  if (wanted.separator && same_set(&attr, &wanted)) return rank_name(attr.name, wanted.name);
  if (wanted.separator == '.' && *wanted.name && is_dotted_name(&attr, word)) return EXACT;

  Rank rank = rank_name(attr.name, word);
  if (attr.separator == '.') return rank;
  /* Inside a set pname is not a name: perlPackages puts "perl5" in all of them. */
  if (attr.separator == '\0' || strcmp(attr.name, "default") == 0) rank = better(rank, rank_name(entry->pname, word));
  /* A pattern is for a whole name, so it is not looked for in descriptions. */
  if (rank == NO_MATCH && !has_wildcard(word) && str_contains(entry->description, word)) rank = DESCRIPTION;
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
  /* Not from the arena: a search does this for every package. */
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
  if (has_wildcard(word)) return -1;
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

int match_similar_in_set(const Entry *entry, const char *word) {
  Split attr = split(entry->attr);
  if (has_wildcard(word) || split(word).separator || attr.separator != '.') return -1;
  return edits(word, strlen(word), attr.name, strlen(attr.name));
}

bool match_pattern(const char *name, const char *pattern) {
  return has_wildcard(pattern) ? glob(name, strlen(name), pattern, strlen(pattern)) : str_contains(name, pattern);
}
