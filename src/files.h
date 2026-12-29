// Role: texts, files and whole folders, for main.c and the packages.
// Receives: paths.
// Produces: their content or their fingerprint. No function here prints an error: only the
//           caller knows what the file was for.
//
// The same code on every system: what depends on it is in system.h.

#ifndef AZUR_FILES_H
#define AZUR_FILES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

// Like printf, into a string that the caller must free. gnu_printf: on Windows too.
char *format_text(const char *format, ...) __attribute__((format(gnu_printf, 1, 2)));

// The first length bytes of text, or all of it if it is shorter. The caller must free the
// result.
char *copy_start(const char *text, size_t length);

// Does the first line end with \r\n, as on Windows, and not with \n?
bool uses_crlf(const char *text);

// The same text where every line ends with \r\n, or with \n. Changes length to that of the
// result, that the caller must free.
char *copy_with_line_ends(const char *text, size_t *length, bool is_crlf);

// Reads the whole stream, with a final '\0' not counted in length, which can be NULL.
// Returns NULL if the reading fails. The caller must free the result.
char *read_stream(FILE *stream, size_t *length);

// The same for a file. Returns NULL if it is unreadable.
char *read_file(const char *path, size_t *length);

// The complete path, without links nor "..". For a file that does not exist yet, the one it will
// have. path itself if its folder does not exist either. The caller must free the result.
char *find_real_path(const char *path);

// Deletes everything in folder whose name starts with prefix.
bool remove_all(const char *folder, const char *prefix);

// Copies the files and folders of from into to, which must not exist. .git and pkg are left
// out. Fails on anything else than a file or a folder, like a link.
bool copy_tree(const char *from, const char *to);

// Fingerprint of the names and contents of a folder: "sha256:...". NULL if something in it
// is unreadable, or is neither a file nor a folder. The caller must free the result.
char *hash_tree(const char *path);

#endif
