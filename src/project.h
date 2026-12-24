// Role: read and write azur.toml, which describes a project, and azur.lock, which notes what
//       is installed.
// Receives: the folder of the project.
// Produces: a Project, or a list of LockedPackage.
//
// Both files use a small part of the TOML format: sections, texts between double quotes
// without escapes, integers and lists of texts.

#ifndef AZUR_PROJECT_H
#define AZUR_PROJECT_H

#include <stdbool.h>

#define PROJECT_FILE "azur.toml"
#define LOCK_FILE "azur.lock"
// Version of these two formats. To increase if an older azur could no longer read them.
#define PROJECT_FORMAT 1

// A line of [dependencies]: name = "address@version".
typedef struct Dependency Dependency;
struct Dependency {
    char *name;
    char *text; // address@version, as the author wrote it.
    Dependency *next;
};

// A line c_libraries = ["curl"].
typedef struct CLibrary CLibrary;
struct CLibrary {
    char *name;
    CLibrary *next;
};

typedef struct {
    char *name;
    char *version;
    char *azur; // Oldest version of Azur that works, or NULL.
    CLibrary *libraries;
    Dependency *dependencies;
} Project;

// A section of azur.lock.
typedef struct LockedPackage LockedPackage;
struct LockedPackage {
    char *name;
    char *address; // From the folder of the project if it is a local folder.
    char *version; // Empty for a local folder.
    char *commit;  // Same.
    char *hash;    // See hash_tree.
    bool is_ignored; // [packages] azur update looks for it again. Not in the file.
    LockedPackage *next;
};

// Small letters, digits, - and _, starting with a letter: neither / nor . so a name can
// never leave the folder pkg/.
bool project_is_name(const char *name);

// Reads folder/azur.toml. shown is what the errors print in place of folder. Returns false
// after reporting an error. The caller must call project_free in every case.
bool project_read(const char *folder, const char *shown, Project *project);
void project_free(Project *project);

// Text of folder/azur.toml with these [dependencies] in place of its own. The rest, comments
// included, does not change. Returns NULL if the file is unreadable. The caller must free the
// result.
char *project_replace_dependencies(const char *folder, const Dependency *dependencies);

// An absent file gives an empty list. The caller must call lock_free in every case.
bool lock_read(const char *folder, LockedPackage **packages);
// Text of the file azur.lock. The caller must free it.
char *lock_text(const LockedPackage *packages);
const LockedPackage *lock_find(const LockedPackage *packages, const char *name);
void lock_free(LockedPackage *packages);

#endif
