// Role: files, folders and other programs, for main.c and the packages.
// Receives: paths and command lines.
// Produces: their content or their result. No function here prints an error: only the
//           caller knows what the file was for.

#ifndef AZUR_FILES_H
#define AZUR_FILES_H

#include <stdbool.h>
#include <stddef.h>

// Like printf, into a string that the caller must free.
char *format_text(const char *format, ...) __attribute__((format(printf, 1, 2)));

// Reads the whole file, with a final '\0' not counted in length, which can be NULL.
// Returns NULL if it is unreadable. The caller must free the result.
char *read_file(const char *path, size_t *length);

// Replaces the content of path, or creates it. If the writing fails, the old content is
// intact: a neighboring file is written first, then takes its place.
bool replace_file(const char *path, const char *text, size_t length);

// Creates a new folder. prefix is the start of its path. The caller must free the result,
// which is NULL on failure.
char *create_unique_folder(const char *prefix);

bool make_folder(const char *path);
bool is_folder(const char *path); // A link does not count.

// Deletes everything in folder whose name starts with prefix.
bool remove_all(const char *folder, const char *prefix);

// Waits until no other azur works in this folder. Returns what to give to unlock_folder, or
// -1 on failure.
int lock_folder(const char *path);
void unlock_folder(int lock);

// Deletes a file, or a folder with everything it contains, even read-only. Links are not
// followed. Succeeds if there is nothing there.
bool remove_tree(const char *path);

// Copies the files and folders of from into to, which must not exist. .git and pkg are left
// out. Fails on anything else than a file or a folder, like a link.
bool copy_tree(const char *from, const char *to);

// Fingerprint of the names and contents of a folder: "sha256:...". NULL if something in it
// is unreadable, or is neither a file nor a folder. The caller must free the result.
char *hash_tree(const char *path);

// Is it a file that we can replace? Not a link: what it designates would not change.
bool is_replaceable(const char *path);

// Delays Ctrl-C and the other stop requests, as long as temporary files exist.
void set_signals_delayed(bool delayed);

// Runs a program, found in PATH, without a shell. arguments ends with NULL. If output is not
// NULL, it receives what the program prints, to free. Returns true if its exit code is 0.
bool run_command(char *const *arguments, char **output);

#endif
