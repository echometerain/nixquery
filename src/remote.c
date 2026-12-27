#include "remote.h"

#include <brotli/decode.h>
#include <ctype.h>
#include <curl/curl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

#include "str.h"

#define LISTING "https://nix-releases.s3.amazonaws.com/?delimiter=/&prefix="
#define FILES "https://releases.nixos.org/"
enum { SHORTEST_REVISION = 7, CHUNK_SIZE = 65536 };

const char *remote_revision(const char *version) {
  const char *dot = strrchr(version, '.');
  if (!dot) return NULL;
  size_t length = strspn(dot + 1, "0123456789abcdef");
  return length >= SHORTEST_REVISION && dot[1 + length] == '\0' ? dot + 1 : NULL;
}

/* ---- Downloading ---- */

static size_t receive(char *data, size_t size, size_t count, void *context) {
  buffer_add(context, data, size * count);
  return size * count;
}

/* The part of the progress bar for downloading. Reading the list takes longer. */
#define DOWNLOAD_SHARE 0.4

static int show_download(void *context, curl_off_t total, curl_off_t done, curl_off_t up_total, curl_off_t up) {
  (void)up_total, (void)up;
  if (total > 0) progress_set(context, DOWNLOAD_SHARE * (double)done / (double)total);
  return 0;
}

/* progress may be NULL. */
static RemoteStatus download(const char *url, Buffer *body, char **problem, Progress *progress) {
  char message[CURL_ERROR_SIZE] = "";
  CURL *curl = curl_easy_init();
  if (!curl) {
    *problem = str_copy("cannot start a download");
    return REMOTE_FAILED;
  }
  curl_easy_setopt(curl, CURLOPT_URL, url);
  curl_easy_setopt(curl, CURLOPT_USERAGENT, "nixquery/" NIXQUERY_VERSION);
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
  curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1000L); /* give up after 15 s below 1 kB/s */
  curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 15L);
  curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, body);
  if (progress) {
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, show_download);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, progress);
  }
  CURLcode code = curl_easy_perform(curl);
  long response = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response);
  curl_easy_cleanup(curl);
  if (code == CURLE_OK) return REMOTE_OK;
  *problem = str_copy(*message ? message : curl_easy_strerror(code));
  return response == 403 || response == 404 ? REMOTE_NOT_PUBLISHED : REMOTE_FAILED;
}

/* ---- Finding the release ---- */

/* The folder in a listing whose name ends with a revision that starts like this one. */
static char *find_in_listing(const char *listing, const char *revision) {
  char *wanted = str_format(".%s", revision);
  char *folder = NULL;
  for (const char *found = listing; !folder && (found = strstr(found, wanted)); found++) {
    const char *end = found + 1 + strspn(found + 1, "0123456789abcdef");
    const char *start = found;
    while (start > listing && start[-1] != '>') start--;
    if (*end == '/' && end[1] == '<') folder = str_format("%.*s", (int)(end + 1 - start), start);
  }
  free(wanted);
  return folder;
}

/* Finds the release's folder, such as "nixos/26.11/nixos-26.11.3221.1fbe61b5b277/". */
static RemoteStatus find_release(const char *listing_url, const char *version, char **folder, char **problem) {
  static const char *const places[] = {
    "nixos/%s/nixos-%s", "nixos/unstable/nixos-%spre", "nixos/%s-small/nixos-%s",
    "nixos/unstable-small/nixos-%spre", "nixpkgs/nixpkgs-%spre",
  };
  /* "26.11" */
  size_t length = strspn(version, "0123456789");
  if (version[length] == '.') length += 1 + strspn(version + length + 1, "0123456789");
  char *series = str_format("%.*s", (int)length, version);
  RemoteStatus status = REMOTE_OK;
  for (size_t i = 0; status == REMOTE_OK && !*folder && i < sizeof places / sizeof *places; i++) {
    char *place = str_format(places[i], series, series); /* some use only the first */
    char *url = str_format("%s%s", listing_url, place);
    Buffer listing = {0};
    status = download(url, &listing, problem, NULL);
    char *text = buffer_text(&listing);
    if (status == REMOTE_OK) *folder = find_in_listing(text, remote_revision(version));
    free(text);
    free(url);
    free(place);
  }
  free(series);
  if (status == REMOTE_NOT_PUBLISHED) return REMOTE_FAILED; /* a listing always exists */
  if (status == REMOTE_OK && !*folder) {
    *problem = str_copy("this revision was never released");
    return REMOTE_NOT_PUBLISHED;
  }
  return status;
}

/* ---- Reading the list ---- */

/* The list is one JSON object of about 400 MB: {"packages": {ATTRIBUTE: {...}, ...}}.
 * To save memory it is cut into its packages, which are parsed one at a time. */
typedef struct {
  int depth;
  bool in_string, escaped;
  Buffer package; /* the current "ATTRIBUTE": {...} */
  Buffer rows;
} Reader;

static void add_field(Buffer *rows, yyjson_val *object, const char *name, const char *end) {
  const char *text = yyjson_get_str(yyjson_obj_get(object, name));
  size_t start = rows->length;
  if (text) buffer_add(rows, text, strlen(text));
  for (size_t i = start; i < rows->length; i++)
    if (strchr("\t\n\r", rows->text[i])) rows->text[i] = ' ';
  buffer_add(rows, end, 1);
}

/* An attribute without the quotes in 'emacsPackages."0x0"', as "nix search" gives it. */
static void add_attribute(Buffer *rows, const char *attribute) {
  for (const char *c = attribute; *c; c++)
    if (*c != '"') buffer_add(rows, c, 1);
}

static bool add_package(Reader *reader) {
  buffer_add(&reader->package, "}", 1);
  /* Turn the comma after the previous package, or the space before the first, into a brace. */
  char *text = reader->package.text + strspn(reader->package.text, " \n");
  if (*text == '"' && text > reader->package.text) text--;
  if (*text != ',' && *text != ' ' && *text != '\n') return false;
  *text = '{';
  yyjson_doc *json = yyjson_read(text, reader->package.length - (size_t)(text - reader->package.text), 0);
  yyjson_obj_iter items = yyjson_obj_iter_with(yyjson_doc_get_root(json));
  yyjson_val *attribute = yyjson_obj_iter_next(&items), *package = yyjson_obj_iter_get_val(attribute);
  if (package) {
    add_attribute(&reader->rows, yyjson_get_str(attribute));
    buffer_add(&reader->rows, "\t", 1);
    add_field(&reader->rows, package, "pname", "\t");
    add_field(&reader->rows, package, "version", "\t");
    add_field(&reader->rows, yyjson_obj_get(package, "meta"), "description", "\n");
  }
  yyjson_doc_free(json);
  reader->package.length = 0;
  return package != NULL;
}

/* Goes to the end of the string that data[start] is in. Returns the position of its closing
 * quote, or length if it goes on in the next chunk. */
static size_t skip_string(Reader *reader, const char *data, size_t start, size_t length) {
  while (start < length) {
    const char *quote = memchr(data + start, '"', length - start);
    size_t end = quote ? (size_t)(quote - data) : length, first = end;
    while (first > start && data[first - 1] == '\\') first--;
    /* An odd number of backslashes escapes what follows. One may be from the last chunk. */
    bool escaped = (end - first) % 2 != (first == start && reader->escaped);
    reader->escaped = !quote && escaped;
    if (quote && !escaped) {
      reader->in_string = false;
      return end;
    }
    start = end + 1;
  }
  return length;
}

static bool read_json(Reader *reader, const char *data, size_t length) {
  enum { IN_PACKAGES = 2 };
  size_t start = 0; /* of what is not yet in reader->package */
  for (size_t i = 0; i < length; i++) {
    if (reader->in_string) {
      i = skip_string(reader, data, i, length);
      continue;
    }
    char c = data[i];
    if (c == '"') reader->in_string = true;
    if (c == '{' && ++reader->depth == IN_PACKAGES) {
      buffer_add(&reader->package, " ", 1);
      start = i + 1;
    }
    if (c == '}' && --reader->depth == IN_PACKAGES) {
      buffer_add(&reader->package, data + start, i + 1 - start);
      start = i + 1;
      if (!add_package(reader)) return false;
    }
  }
  if (reader->depth >= IN_PACKAGES) buffer_add(&reader->package, data + start, length - start);
  return true;
}

/* Unpacks and reads the list. NULL if it is damaged. */
static char *read_list(const Buffer *packed, Progress *progress) {
  BrotliDecoderState *decoder = BrotliDecoderCreateInstance(NULL, NULL, NULL);
  /* The file is packed with a larger window than the default allows. */
  BrotliDecoderSetParameter(decoder, BROTLI_DECODER_PARAM_LARGE_WINDOW, 1);
  Reader reader = {0};
  uint8_t *chunk = mem_resize(NULL, CHUNK_SIZE, 1);
  const uint8_t *input = (const uint8_t *)packed->text;
  size_t input_left = packed->length;
  BrotliDecoderResult result = BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT;
  bool valid = true;
  while (valid && result == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT) {
    uint8_t *output = chunk;
    size_t output_left = CHUNK_SIZE;
    result = BrotliDecoderDecompressStream(decoder, &input_left, &input, &output_left, &output, NULL);
    valid = read_json(&reader, (const char *)chunk, CHUNK_SIZE - output_left);
    progress_set(progress, 1 - (1 - DOWNLOAD_SHARE) * (double)input_left / (double)packed->length);
  }
  BrotliDecoderDestroyInstance(decoder);
  free(chunk);
  free(reader.package.text);
  valid = valid && result == BROTLI_DECODER_RESULT_SUCCESS && reader.depth == 0 && reader.rows.length > 0;
  char *rows = buffer_text(&reader.rows);
  if (valid) return rows;
  free(rows);
  return NULL;
}

RemoteStatus remote_packages(const char *version, char **rows, char **problem, Progress *progress) {
  /* For tests: a folder with the same files, as a file:// address. */
  const char *replacement = getenv("NIXQUERY_RELEASES");
  char *listing = replacement ? str_format("%s/listing/", replacement) : str_copy(LISTING);
  char *files = replacement ? str_format("%s/files/", replacement) : str_copy(FILES);
  char *folder = NULL;
  RemoteStatus status = find_release(listing, version, &folder, problem);
  if (status == REMOTE_OK) {
    char *url = str_format("%s%spackages.json.br", files, folder);
    Buffer packed = {0};
    status = download(url, &packed, problem, progress);
    if (status == REMOTE_OK && !(*rows = read_list(&packed, progress))) {
      *problem = str_format("%s is damaged", url);
      status = REMOTE_FAILED;
    }
    free(packed.text);
    free(url);
  }
  free(folder);
  free(files);
  free(listing);
  return status;
}
