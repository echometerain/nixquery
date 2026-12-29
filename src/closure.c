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

/* Only layout 2 has names without the folder. */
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

/* A store path in the JSON. */
typedef struct {
  const char *name;
  yyjson_val *value; /* {"deriver": NAME or null, "narSize": NUMBER, "references": [NAME, ...], ...} */
} Item;

/* Finds the store paths in any of the layouts:
 *   2: {"info": {NAME: VALUE, ...}, ...}
 *   1: {PATH: VALUE, ...}, from an older Nix
 *   [{"path": PATH, and the rest of VALUE}, ...], from Lix */
static Item *find_items(yyjson_val *root, size_t *count) {
  yyjson_val *info = yyjson_obj_get(root, "info"), *name, *value;
  if (!info) info = root;
  *count = yyjson_is_arr(info) ? yyjson_arr_size(info) : yyjson_obj_size(info);
  Item *items = arena_alloc(*count + 1, sizeof *items);
  size_t i, size;
  yyjson_arr_foreach(info, i, size, value) items[i] = (Item){yyjson_get_str(yyjson_obj_get(value, "path")), value};
  yyjson_obj_foreach(info, i, size, name, value) items[i] = (Item){yyjson_get_str(name), value};
  return items;
}

/* Returns an empty closure if the JSON has something else. */
static Closure read_closure(yyjson_val *root) {
  size_t count;
  Item *items = find_items(root, &count);
  Closure closure = {.items = arena_alloc(count + 1, sizeof *closure.items)};
  for (size_t i = 0; i < count; i++) {
    yyjson_val *size = yyjson_obj_get(items[i].value, "narSize");
    const char *deriver = yyjson_get_str(yyjson_obj_get(items[i].value, "deriver"));
    if (!items[i].name || !yyjson_is_int(size)) return (Closure){0};
    closure.items[closure.count++] = (StorePath){
      .path = full_path(items[i].name),
      .deriver = str_copy(deriver ? deriver : ""),
      .size = (long long)yyjson_get_sint(size),
    };
  }
  if (closure.count) qsort(closure.items, closure.count, sizeof *closure.items, compare_paths);
  for (size_t i = 0; i < count; i++) {
    StorePath *item = (StorePath *)closure_find(&closure, full_path(items[i].name));
    yyjson_val *references = yyjson_obj_get(items[i].value, "references");
    if (item->references || !read_references(&closure, item, references)) return (Closure){0};
  }
  return closure;
}

bool closure_finish(const Running *running, const StrList *paths, Closure *closure) {
  if (!running->child) return true; /* nothing to ask */
  RunResult answer = run_finish(running, NULL);
  /* Nix before 2.33 and Lix do not know the option, and always use a layout of their own. */
  if (answer.status != 0 && strstr(answer.error, FORMAT_OPTION)) {
    run_result_free(&answer);
    Running again = start(paths, false);
    answer = run_finish(&again, NULL);
  }
  if (answer.status == 0) {
    yyjson_doc *json = yyjson_read(answer.out, strlen(answer.out), 0);
    *closure = read_closure(yyjson_doc_get_root(json));
    yyjson_doc_free(json);
    if (!closure_has_all(closure, paths)) {
      ui_error("nix path-info gave no usable answer");
      *closure = (Closure){0};
    }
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
