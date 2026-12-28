#ifndef FILES_H
#define FILES_H

#include <stdbool.h>
#include <stdio.h>

#include "str.h"

/* Files and folders. */

bool has_file(const char *folder, const char *file);
StrList folder_names(const char *folder); /* of all in it, also hidden ones, in no order; none if it cannot be read */
bool folder_create(const char *folder);   /* with its parents */

char *file_rest(FILE *file); /* all that was not read yet; closes the file; free it */
/* Replaces a file in one step, so that a failure keeps the old one. Makes its folder. Sets errno on failure. */
bool file_replace(const char *path, const char *format, ...) __attribute__((format(printf, 2, 3)));

#endif
