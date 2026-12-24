// Role: the commands that manage packages, and the check of those a program imports.
// Receives: the folder of a project, with its azur.toml and its azur.lock.
// Produces: the folder pkg/, with one folder per package, and azur.lock up to date.

#ifndef AZUR_PACKAGES_H
#define AZUR_PACKAGES_H

#include <stdbool.h>

#define PACKAGES_FOLDER "pkg"

// All work in the current folder, and return false after reporting an error. The project
// then stays as it was.
bool packages_init(void);
bool packages_add(const char *address);
bool packages_remove(const char *name);
bool packages_install(void);
bool packages_update(const char *name); // NULL: all of them.

typedef enum { PACKAGE_READY, PACKAGE_MISSING, PACKAGE_MODIFIED } PackageState;

// Is the folder pkg/name of this project the one azur.lock describes?
PackageState packages_check(const char *project_folder, const char *name);

#endif
