// Role: the places where packages come from: a git repository or a local folder.
// Receives: an address and a version.
// Produces: the files of the package, in a folder.
//
// packages.c only knows this interface. To add another place, such as a central registry,
// only source.c changes.

#ifndef AZUR_SOURCE_H
#define AZUR_SOURCE_H

#include <stdbool.h>

typedef struct {
    // Complete: user/repo has become https://github.com/user/repo. Two equal addresses are the
    // same package. A local folder starts from that of the project.
    char *address;
    char *version; // Empty if it is not given, or for a local folder.
    bool is_folder;
} Source;

// Reads ADDRESS or ADDRESS@VERSION. A local folder starts from base. Returns false after
// reporting an error. The caller must call source_free in every case.
bool source_parse(const char *text, const char *base, Source *source);
void source_free(Source *source);

// Puts the files in folder, which must not exist, with the help of temporary files beside it.
// commit is the one to use, or empty to look for the version. found receives the commit
// used, empty for a local folder, to free. Returns false after reporting an error.
bool source_fetch(const Source *source, const char *commit, const char *folder, char **found);

// The latest version made of three numbers, compatible with source->version if it has one.
// Returns NULL after reporting an error. The caller must free the result.
char *source_latest(const Source *source);

#endif
