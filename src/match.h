#ifndef MATCH_H
#define MATCH_H

#include <stdbool.h>

#include "str.h"

/* An available package. attr is "ripgrep", "emacsPackages.benchstat" or, for a
 * flake input, "zen-browser#twilight". */
typedef struct {
  const char *attr, *pname, *version, *description;
} Entry;

typedef enum { NO_MATCH, EXACT, PREFIX, CONTAINS, DESCRIPTION } Rank; /* lower is better, except NO_MATCH */

Rank match_entry(const Entry *entry, const StrList *words); /* the worst rank of all words; they may have * and ? */
int match_similar(const Entry *entry, const char *word);    /* edits needed, or -1 if not similar */
int match_similar_in_set(const Entry *entry, const char *word); /* the same for the own names in all sets */
int match_distance(const char *a, const char *b);           /* ignores case; a swap of neighbours is 1 */
bool match_pattern(const char *name, const char *pattern);  /* substring, or whole name with * and ? */

const char *entry_own_name(const Entry *entry); /* after the '#' or the last '.', else attr */
bool entry_top_level(const Entry *entry);

/* Whether a is the better of two attributes for one package: the shorter, then the
 * first alphabetically. */
bool attr_is_better(const char *a, const char *b);

#endif
