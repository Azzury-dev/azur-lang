// Role: what the compiler asks of the system: files, folders, other programs, signals.
// Receives: paths and command lines. All the texts are in UTF-8, and / separates the folders,
//           on Windows too.
// Produces: their content or their result. No function here prints an error: only the
//           caller knows what the file was for.
//
// There is one version per system, system_linux.c and system_windows.c: the Makefile takes the
// right one. The rest of the compiler does not know on which system it runs.

#ifndef AZUR_SYSTEM_H
#define AZUR_SYSTEM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

// "" or ".exe".
extern const char *const system_program_ending;

// To call first in main.
void system_start(void);

// --- Paths ---

// The folder of the compiler, with a / at the end. The caller must free the result.
char *system_compiler_folder(void);

// Where to put temporary files. The caller must not free the result.
const char *system_temporary_folder(void);

// Replaces the separators of the system by /, in a path typed by the user.
void system_clean_path(char *path);

// Does it start from the top of a disk, and not from the current folder?
bool system_is_absolute(const char *path);

// Can path, which comes from a package, be opened without danger? On Windows, some lead to
// another disk, another computer or a device, and opening them is already an action.
bool system_is_harmless(const char *path);

// Length of what designates the disk at the start of path: 1 for /folder, 0 for folder.
size_t system_root_length(const char *path);

// The complete path, without links nor "..". NULL if there is nothing there. The caller must
// free the result.
char *system_real_path(const char *path);

// --- Files ---

bool system_exists(const char *path); // Sees a link that leads nowhere.
bool system_is_file(const char *path); // A link does not count.
bool system_is_folder(const char *path); // Same.

// Two ways of writing the path of the same file?
bool system_is_same_file(const char *first, const char *second);

// Is it a file that we can replace? Not a link: what it designates would not change.
bool system_is_replaceable(const char *path);

// Replaces the content of path, or creates it. If the writing fails, the old content is
// intact: a neighboring file is written first, then takes its place.
// path must not be a link: the link would be replaced, not the file it designates.
bool system_replace_file(const char *path, const char *text, size_t length);

// Gives to the second file the permissions of the first one.
bool system_copy_permissions(const char *from, const char *to);

// Replaces the file to, if there is one.
bool system_rename(const char *from, const char *to);
// Gives a second name to a file.
bool system_link(const char *path, const char *second);

// --- Folders ---

// Creates a new folder. prefix is the start of its path. The caller must free the result,
// which is NULL on failure.
char *system_create_unique_folder(const char *prefix);
bool system_make_folder(const char *path);
bool system_remove_empty_folder(const char *path);

// The names of what the folder contains, sorted byte by byte. Returns NULL on failure. The
// caller must free each name, then the list.
char **system_list_folder(const char *path, size_t *count);

// Deletes a file, or a folder with everything it contains, even read-only. Links are not
// followed. Succeeds if there is nothing there.
bool system_remove_tree(const char *path);

// Waits until no other azur works in this folder. Returns NULL on failure. The system releases
// the lock by itself if azur is killed.
typedef struct FolderLock FolderLock;
FolderLock *system_lock_folder(const char *path);
void system_unlock_folder(FolderLock *lock); // NULL is allowed.

// --- Other programs ---

// Delays Ctrl-C and the other stop requests, as long as temporary files exist.
void system_set_signals_delayed(bool delayed);

// Runs a program, found in PATH, without a shell. arguments ends with NULL. If output is not
// NULL, it receives what the program prints, to free. Returns true if its exit code is 0.
bool system_run_command(char *const *arguments, char **output);

// Runs a program just compiled, then deletes its folder: azur run. Its input, its output, its
// exit code and Ctrl-C work as if it had been launched by hand. Returns only on failure, with
// the reason.
const char *system_run_program(const char *path, char **arguments,
                               void (*delete_files)(void *context), void *context);

// The variables of the environment, for the next programs.
void system_set_variable(const char *name, const char *value);
void system_unset_variable(const char *name);

// --- Texts ---

// Writes with fprintf and fputs into memory.
typedef struct {
    FILE *stream; // NULL on failure.
    char *text;   // To free. Up to date after a flush, and may move at the next one.
    size_t length;
} TextStream;
void system_open_text(TextStream *text);
void system_flush_text(TextStream *text);
void system_close_text(TextStream *text);

#endif
