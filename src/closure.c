#include "closure.h"

#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

#include "store_path.h"
#include "ui.h"

/* The layout of the JSON depends on the version of Nix, unless one is asked for. */
#define FORMAT_OPTION "--json-format"

static Running start(const StrList *paths, bool with_format) {
  static const char *const fixed[] = {
    "nix", "--extra-experimental-features", "nix-command flakes", "path-info", "--json", "--recursive",
    FORMAT_OPTION, "2",
  };
  size_t length = sizeof fixed / sizeof *fixed - (with_format ? 0 : 2);
  if (paths->count == 0) return (Running){0};
  const char **argv = arena_alloc(length + paths->count + 1, sizeof *argv);
  memcpy(argv, fixed, length * sizeof *argv);
  memcpy(argv + length, paths->items, paths->count * sizeof *argv);
  argv[length + paths->count] = NULL;
  return run_start((char *const *)argv);
}

Running closure_start(const StrList *paths) {
  return start(paths, true);
}

static int compare_paths(const void *a, const void *b) {
  return strcmp(((const StorePath *)a)->path, ((const StorePath *)b)->path);
}

const StorePath *closure_find(const Closure *closure, const char *path) {
  StorePath wanted = {.path = (char *)path};
  return closure->count ? bsearch(&wanted, closure->items, closure->count, sizeof wanted, compare_paths) : NULL;
}

/* Layout 2 has names without the folder. */
static char *full_path(const char *name) {
  return *name == '/' ? str_copy(name) : str_format("%s/%s", store_dir(), name);
}

/* False if a reference is missing or is not in the closure. */
static bool read_references(const Closure *closure, StorePath *item, yyjson_val *references) {
  if (!yyjson_is_arr(references)) return false;
  item->references = arena_alloc(yyjson_arr_size(references) + 1, sizeof *item->references);
  yyjson_arr_iter names = yyjson_arr_iter_with(references);
  for (yyjson_val *name; (name = yyjson_arr_iter_next(&names));) {
    const StorePath *found = yyjson_is_str(name) ? closure_find(closure, full_path(yyjson_get_str(name))) : NULL;
    if (!found) return false;
    item->references[item->reference_count++] = (size_t)(found - closure->items);
  }
  return true;
}

/* {"info": {NAME: {"deriver": NAME or null, "narSize": NUMBER, "references": [NAME, ...], ...}, ...}, ...}
 * Layout 1, from an older Nix, is only what "info" has here, with whole paths. Returns an empty closure if
 * it is neither. */
static Closure read_closure(yyjson_val *root) {
  yyjson_val *info = yyjson_obj_get(root, "info");
  if (!info) info = root;
  Closure closure = {.items = arena_alloc(yyjson_obj_size(info) + 1, sizeof *closure.items)};
  yyjson_obj_iter names = yyjson_obj_iter_with(info);
  for (yyjson_val *name; (name = yyjson_obj_iter_next(&names));) {
    yyjson_val *value = yyjson_obj_iter_get_val(name), *size = yyjson_obj_get(value, "narSize");
    const char *deriver = yyjson_get_str(yyjson_obj_get(value, "deriver"));
    if (!yyjson_is_int(size)) return (Closure){0};
    closure.items[closure.count++] = (StorePath){
      .path = full_path(yyjson_get_str(name)),
      .deriver = str_copy(deriver ? deriver : ""),
      .size = (long long)yyjson_get_sint(size),
    };
  }
  if (closure.count) qsort(closure.items, closure.count, sizeof *closure.items, compare_paths);
  names = yyjson_obj_iter_with(info);
  for (yyjson_val *name; (name = yyjson_obj_iter_next(&names));) {
    StorePath *item = (StorePath *)closure_find(&closure, full_path(yyjson_get_str(name)));
    yyjson_val *references = yyjson_obj_get(yyjson_obj_iter_get_val(name), "references");
    if (item->references || !read_references(&closure, item, references)) return (Closure){0};
  }
  return closure;
}

bool closure_finish(const Running *running, const StrList *paths, Closure *closure) {
  if (!running->child) return true; /* nothing to ask */
  RunResult answer = run_finish(running, NULL);
  /* Before 2.33, Nix does not know the option, and always uses layout 1. */
  if (answer.status != 0 && strstr(answer.error, FORMAT_OPTION)) {
    run_result_free(&answer);
    Running again = start(paths, false);
    answer = run_finish(&again, NULL);
  }
  if (answer.status == 0) {
    yyjson_doc *json = yyjson_read(answer.out, strlen(answer.out), 0);
    *closure = read_closure(yyjson_doc_get_root(json));
    yyjson_doc_free(json);
    if (!closure->count) ui_error("nix path-info gave no usable answer");
  } else {
    ui_error("%s", run_nix_error(&answer));
  }
  run_result_free(&answer);
  return closure->count > 0;
}

bool closure_load(const StrList *paths, Closure *closure) {
  Running running = closure_start(paths);
  return closure_finish(&running, paths, closure);
}

bool closure_has_all(const Closure *closure, const StrList *paths) {
  for (size_t i = 0; i < paths->count; i++)
    if (!closure_find(closure, paths->items[i])) return false;
  return closure->count > 0;
}

/* Marks the positions of the paths that are in the closure. */
static bool *mark_paths(const Closure *closure, const StrList *paths) {
  bool *marked = arena_alloc(closure->count + 1, sizeof *marked);
  memset(marked, 0, closure->count * sizeof *marked);
  for (size_t i = 0; i < paths->count; i++) {
    const StorePath *found = closure_find(closure, paths->items[i]);
    if (found) marked[found - closure->items] = true;
  }
  return marked;
}

static void add_marked(const Closure *closure, const bool *marked, StrList *result) {
  for (size_t i = 0; i < closure->count; i++)
    if (marked[i]) list_add(result, closure->items[i].path);
}

void closure_references(const Closure *closure, const StrList *paths, StrList *result) {
  bool *from = mark_paths(closure, paths), *marked = mark_paths(closure, &(StrList){0});
  for (size_t i = 0; i < closure->count; i++)
    for (size_t j = 0; from[i] && j < closure->items[i].reference_count; j++)
      marked[closure->items[i].references[j]] = true;
  add_marked(closure, marked, result);
}

void closure_referrers(const Closure *closure, const StrList *paths, StrList *result) {
  bool *to = mark_paths(closure, paths), *marked = mark_paths(closure, &(StrList){0});
  for (size_t i = 0; i < closure->count; i++)
    for (size_t j = 0; j < closure->items[i].reference_count; j++)
      if (to[closure->items[i].references[j]]) marked[i] = true;
  add_marked(closure, marked, result);
}

long long closure_size(const Closure *closure, const StrList *paths) {
  bool *seen = mark_paths(closure, paths);
  size_t *todo = arena_alloc(closure->count + 1, sizeof *todo), count = 0;
  long long total = 0;
  for (size_t i = 0; i < closure->count; i++)
    if (seen[i]) todo[count++] = i;
  while (count) {
    const StorePath *item = &closure->items[todo[--count]];
    total += item->size;
    for (size_t i = 0; i < item->reference_count; i++) {
      size_t next = item->references[i];
      if (!seen[next]) todo[count++] = next;
      seen[next] = true;
    }
  }
  return total;
}
