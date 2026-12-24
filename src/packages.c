// Role: the commands that manage packages, and the check of those a program imports.
// Receives: the folder of a project, with its azur.toml and its azur.lock.
// Produces: the folder pkg/, with one folder per package, and azur.lock up to date.
//
// add, remove, install and update do the same thing with a different list of dependencies:
// 1. require follows the dependencies, then theirs, and gets each package in a temporary
//    folder, pkg/.new-XXXXXX. A package has a single version: the highest one asked for.
// 2. install_all puts them in their place, all at once, and writes azur.lock.
// An error in step 1 therefore changes nothing.

// Makes strdup and getcwd visible.
#define _POSIX_C_SOURCE 200809L

#include "packages.h"

#include "diagnostic.h"
#include "files.h"
#include "memory.h"
#include "project.h"
#include "source.h"
#include "version.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define THIS_PROJECT "this project"
// Each package can ask for others: without a limit, a hostile one would never stop.
#define MAX_PACKAGES 200

typedef struct Package Package;
struct Package {
    Source source;
    Project project; // What its azur.toml says.
    char *commit;
    char *hash;
    char *asked_by; // Who wants this version, for the errors.
    char *folder;   // pkg/NAME if it is already installed, otherwise in the temporary folder.
    bool is_new;
    bool is_needed; // Reached from the project, once all the versions are chosen.
    Package *next;
};

typedef struct {
    Project project;
    LockedPackage *locked;
    char *temporary; // NULL as long as nothing was downloaded.
    int count;       // Number of packages obtained.
    Package *packages;
} Resolution;

static bool fail(DiagnosticKind kind, char *detail) {
    diagnostic_report_tool(kind, detail);
    free(detail);
    return false;
}

// --- Obtaining a package ---

static void clear_package(Package *package) {
    source_free(&package->source);
    project_free(&package->project);
    free(package->commit);
    free(package->hash);
    free(package->asked_by);
    free(package->folder);
}

static Package *find_package(const Resolution *resolution, const char *address) {
    Package *package = resolution->packages;
    while (package != NULL && strcmp(package->source.address, address) != 0) {
        package = package->next;
    }
    return package;
}

// What azur.lock says of this source, unless its version changed.
static const LockedPackage *find_locked(const Resolution *resolution, const Source *source) {
    for (const LockedPackage *locked = resolution->locked; locked != NULL;
         locked = locked->next) {
        if (!locked->is_ignored && strcmp(locked->address, source->address) == 0 &&
            strcmp(locked->version, source->version) == 0) {
            return locked;
        }
    }
    return NULL;
}

// Uses pkg/NAME if it is there. Returns false after reporting an error.
static bool use_installed(Package *package, const LockedPackage *locked) {
    char *folder = format_text("%s/%s", PACKAGES_FOLDER, locked->name);
    if (!is_folder(folder)) {
        free(folder);
        return true;
    }
    package->folder = folder;
    package->hash = hash_tree(folder);
    package->commit = strdup(locked->commit);
    if (package->hash == NULL || strcmp(package->hash, locked->hash) != 0) {
        return fail(DIAG_PACKAGE_CHANGED,
                    format_text("%s was modified (delete it to install it again)", folder));
    }
    return true;
}

static bool create_temporary(Resolution *resolution) {
    if (resolution->temporary != NULL) {
        return true;
    }
    if (is_folder(PACKAGES_FOLDER) || make_folder(PACKAGES_FOLDER)) {
        resolution->temporary = create_unique_folder(PACKAGES_FOLDER "/.new");
    }
    return resolution->temporary != NULL ||
           fail(DIAG_CANNOT_WRITE_FILE, strdup(PACKAGES_FOLDER));
}

// locked is NULL if azur.lock does not know this version.
static bool download(Resolution *resolution, Package *package, const LockedPackage *locked) {
    if (!create_temporary(resolution)) {
        return false;
    }
    package->is_new = true;
    package->folder = format_text("%s/%d", resolution->temporary, resolution->count);
    printf("Getting %s %s\n", package->source.address, package->source.version);
    fflush(stdout);
    if (!source_fetch(&package->source, locked != NULL ? locked->commit : "",
                      package->folder, &package->commit)) {
        return false;
    }
    package->hash = hash_tree(package->folder);
    if (package->hash == NULL) {
        return fail(DIAG_CANNOT_FETCH, format_text("%s (it contains something else than "
                                                   "files and folders)",
                                                   package->source.address));
    }
    if (locked != NULL && strcmp(package->hash, locked->hash) != 0) {
        return fail(DIAG_PACKAGE_CHANGED,
                    format_text("%s %s has other files than before (azur update %s accepts "
                                "them)", package->source.address, package->source.version,
                                locked->name));
    }
    return true;
}

// Two packages would need the same folder.
static bool check_name(const Resolution *resolution, const Package *package,
                       const char *wanted) {
    const char *name = package->project.name;
    if (wanted != NULL && strcmp(name, wanted) != 0) {
        return fail(DIAG_PACKAGE_NAME,
                    format_text("%s is called \"%s\" in its azur.toml, not \"%s\"",
                                package->source.address, name, wanted));
    }
    for (const Package *other = resolution->packages; other != NULL; other = other->next) {
        if (other != package && strcmp(other->project.name, name) == 0) {
            return fail(DIAG_PACKAGE_NAME, format_text("%s and %s are both called \"%s\"",
                                                       other->source.address,
                                                       package->source.address, name));
        }
    }
    return true;
}

// Fills package, which only has its source.
static bool obtain(Resolution *resolution, Package *package, const char *wanted) {
    const LockedPackage *locked = find_locked(resolution, &package->source);
    resolution->count++;
    if (resolution->count > MAX_PACKAGES) {
        return fail(DIAG_CANNOT_FETCH, format_text("more than %d packages", MAX_PACKAGES));
    }
    if (locked != NULL && !use_installed(package, locked)) {
        return false;
    }
    return (package->folder != NULL || download(resolution, package, locked)) &&
           project_read(package->folder, &package->project) &&
           check_name(resolution, package, wanted);
}

// --- Following the dependencies ---

typedef enum { KEEP_VERSION, TAKE_NEWER, CONFLICT } Choice;

static Choice choose_version(const char *current, const char *asked) {
    int left[3];
    int right[3];
    if (strcmp(current, asked) == 0) {
        return KEEP_VERSION;
    }
    if (!version_parse(current, left) || !version_parse(asked, right) ||
        !version_is_compatible(left, right)) {
        return CONFLICT;
    }
    return version_compare(right, left) > 0 ? TAKE_NEWER : KEEP_VERSION;
}

// Reads a dependency of who. base is the folder of who, or NULL if it comes from git: a path
// on this computer would then make no sense.
static bool read_source(const char *text, const char *base, const char *who, Source *source) {
    if (!source_parse(text, base != NULL ? base : ".", source)) {
        return false;
    }
    bool is_local = source->address[0] == '.' || source->address[0] == '/';
    if (is_local && base == NULL) {
        return fail(DIAG_WRONG_ADDRESS,
                    format_text("%s, asked by %s, is on another computer", text, who));
    }
    if (!source->is_folder && source->version[0] == '\0') {
        return fail(DIAG_NO_VERSION, format_text("%s, asked by %s", text, who));
    }
    return true;
}

static const char *package_base(const Package *package) {
    return package->source.is_folder ? package->source.address : NULL;
}

static bool require(Resolution *resolution, const Dependency *dependency, const char *base,
                    const char *who);

static bool require_all(Resolution *resolution, const Project *project, const char *base,
                        const char *who) {
    for (const Dependency *dependency = project->dependencies; dependency != NULL;
         dependency = dependency->next) {
        if (!require(resolution, dependency, base, who)) {
            return false;
        }
    }
    return true;
}

// Takes source.
static bool obtain_and_follow(Resolution *resolution, Package *package, Source source,
                              const char *name, const char *who) {
    package->source = source;
    package->asked_by = strdup(who);
    return obtain(resolution, package, name) &&
           require_all(resolution, &package->project, package_base(package),
                       package->project.name);
}

// Makes sure that the dependency of who is in the list, with a version that suits it.
static bool require(Resolution *resolution, const Dependency *dependency, const char *base,
                    const char *who) {
    Source source;
    if (!read_source(dependency->text, base, who, &source)) {
        source_free(&source);
        return false;
    }
    Package *package = find_package(resolution, source.address);
    if (package == NULL) {
        package = allocate(sizeof(Package));
        package->next = resolution->packages;
        resolution->packages = package;
        return obtain_and_follow(resolution, package, source, dependency->name, who);
    }
    switch (choose_version(package->source.version, source.version)) {
    case TAKE_NEWER: {
        Package *next = package->next;
        clear_package(package);
        memset(package, 0, sizeof(*package));
        package->next = next;
        return obtain_and_follow(resolution, package, source, dependency->name, who);
    }
    case CONFLICT:
        fail(DIAG_PACKAGE_CONFLICT,
             format_text("%s asks for %s %s, but %s asks for %s", package->asked_by,
                         source.address, package->source.version, who, source.version));
        source_free(&source);
        return false;
    case KEEP_VERSION:
        break;
    }
    source_free(&source);
    return true;
}

// A package that only an abandoned version asked for stays unmarked.
static void mark_needed(const Resolution *resolution, const Project *project,
                        const char *base) {
    for (const Dependency *dependency = project->dependencies; dependency != NULL;
         dependency = dependency->next) {
        Source source;
        source_parse(dependency->text, base != NULL ? base : ".", &source);
        Package *package = find_package(resolution, source.address);
        if (package != NULL && !package->is_needed) {
            package->is_needed = true;
            mark_needed(resolution, &package->project, package_base(package));
        }
        source_free(&source);
    }
}

// --- Installing ---

static bool is_still_needed(const Resolution *resolution, const char *name) {
    for (const Package *package = resolution->packages; package != NULL;
         package = package->next) {
        if (package->is_needed && strcmp(package->project.name, name) == 0) {
            return true;
        }
    }
    return false;
}

// We only delete what azur installed and nobody modified.
static bool can_delete(const Resolution *resolution, const char *name) {
    char *folder = format_text("%s/%s", PACKAGES_FOLDER, name);
    const LockedPackage *locked = lock_find(resolution->locked, name);
    bool can_delete = access(folder, F_OK) != 0;
    if (!can_delete && locked != NULL) {
        char *hash = hash_tree(folder);
        can_delete = hash != NULL && strcmp(hash, locked->hash) == 0;
        free(hash);
    }
    if (!can_delete) {
        fail(DIAG_PACKAGE_CHANGED, format_text("%s contains files that azur did not install "
                                               "(move or delete it)", folder));
    }
    free(folder);
    return can_delete;
}

static bool can_delete_all(const Resolution *resolution) {
    bool success = true;
    for (const Package *package = resolution->packages; package != NULL;
         package = package->next) {
        if (package->is_needed && package->is_new) {
            success = can_delete(resolution, package->project.name) && success;
        }
    }
    for (const LockedPackage *locked = resolution->locked; locked != NULL;
         locked = locked->next) {
        if (!is_still_needed(resolution, locked->name)) {
            success = can_delete(resolution, locked->name) && success;
        }
    }
    return success;
}

static bool remove_package(const char *name) {
    char *folder = format_text("%s/%s", PACKAGES_FOLDER, name);
    bool success = access(folder, F_OK) != 0 || remove_tree(folder);
    if (!success) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, folder);
    }
    free(folder);
    return success;
}

static bool put_in_place(const Package *package) {
    char *folder = format_text("%s/%s", PACKAGES_FOLDER, package->project.name);
    bool success = remove_package(package->project.name) &&
                   (rename(package->folder, folder) == 0 ||
                    fail(DIAG_CANNOT_WRITE_FILE, strdup(folder)));
    free(folder);
    return success;
}

static void print_package(const Package *package) {
    printf("%s %s", package->project.name, package->project.version);
    if (package->project.libraries != NULL) {
        fputs(", which needs these C libraries:", stdout);
    }
    for (const CLibrary *library = package->project.libraries; library != NULL;
         library = library->next) {
        printf(" %s", library->name);
    }
    putchar('\n');
}

static LockedPackage *lock_package(const Package *package) {
    LockedPackage *locked = allocate(sizeof(LockedPackage));
    locked->name = strdup(package->project.name);
    locked->address = strdup(package->source.address);
    locked->version = strdup(package->source.version);
    locked->commit = strdup(package->commit);
    locked->hash = strdup(package->hash);
    return locked;
}

// Sorted by name: the file then changes as little as possible from one time to the next.
static void insert_sorted(LockedPackage **list, LockedPackage *locked) {
    while (*list != NULL && strcmp((*list)->name, locked->name) < 0) {
        list = &(*list)->next;
    }
    locked->next = *list;
    *list = locked;
}

static bool install_all(const Resolution *resolution) {
    if (!can_delete_all(resolution)) {
        return false;
    }
    bool success = true;
    for (const LockedPackage *locked = resolution->locked; locked != NULL;
         locked = locked->next) {
        if (!is_still_needed(resolution, locked->name)) {
            success = remove_package(locked->name) && success;
        }
    }
    LockedPackage *installed = NULL;
    for (const Package *package = resolution->packages; package != NULL;
         package = package->next) {
        if (package->is_needed) {
            success = (!package->is_new || put_in_place(package)) && success;
            insert_sorted(&installed, lock_package(package));
            print_package(package);
        }
    }
    success = success && lock_write(".", installed);
    lock_free(installed);
    return success;
}

// --- Commands ---

// The caller must call finish in every case.
static bool start(Resolution *resolution) {
    memset(resolution, 0, sizeof(*resolution));
    if (access(PROJECT_FILE, F_OK) != 0) {
        diagnostic_report_tool(DIAG_NO_PROJECT, NULL);
        return false;
    }
    set_signals_delayed(true); // Until the temporary folder is deleted.
    return project_read(".", &resolution->project) && lock_read(".", &resolution->locked);
}

static bool finish(Resolution *resolution, bool success) {
    if (resolution->temporary != NULL) {
        remove_tree(resolution->temporary);
    }
    rmdir(PACKAGES_FOLDER); // Only succeeds if it is empty.
    while (resolution->packages != NULL) {
        Package *next = resolution->packages->next;
        clear_package(resolution->packages);
        free(resolution->packages);
        resolution->packages = next;
    }
    project_free(&resolution->project);
    lock_free(resolution->locked);
    free(resolution->temporary);
    set_signals_delayed(false);
    return success;
}

// Installs what resolution->project asks for.
static bool resolve(Resolution *resolution) {
    if (!require_all(resolution, &resolution->project, ".", THIS_PROJECT)) {
        return false;
    }
    mark_needed(resolution, &resolution->project, ".");
    return install_all(resolution);
}

bool packages_install(void) {
    Resolution resolution;
    return finish(&resolution, start(&resolution) && resolve(&resolution));
}

static void delete_dependency(Dependency **place) {
    Dependency *dependency = *place;
    *place = dependency->next;
    free(dependency->name);
    free(dependency->text);
    free(dependency);
}

bool packages_remove(const char *name) {
    Resolution resolution;
    bool success = start(&resolution);
    Dependency **place = &resolution.project.dependencies;
    while (*place != NULL && strcmp((*place)->name, name) != 0) {
        place = &(*place)->next;
    }
    if (success && *place == NULL) {
        diagnostic_report_tool(DIAG_UNKNOWN_PACKAGE, name);
        success = false;
    }
    if (success) {
        delete_dependency(place);
        success = resolve(&resolution) && project_set_dependency(".", name, NULL);
    }
    return finish(&resolution, success);
}

// text without its version, followed by version.
static char *with_version(const char *text, const Source *source, const char *version) {
    size_t length = strlen(text);
    if (source->version[0] != '\0') {
        length -= strlen("@") + strlen(source->version);
    }
    return format_text("%.*s@%s", (int)length, text, version);
}

// Adds the latest version to an address without a version. Returns NULL after reporting an
// error. The caller must free the result.
static char *complete_address(const char *text) {
    Source source;
    char *result = NULL;
    if (source_parse(text, ".", &source)) {
        if (source.is_folder || source.version[0] != '\0') {
            result = strdup(text);
        } else {
            char *latest = source_latest(&source);
            result = latest != NULL ? with_version(text, &source, latest) : NULL;
            free(latest);
        }
    }
    source_free(&source);
    return result;
}

// A new version of the same package replaces the previous one.
static void forget_address(Project *project, const char *text) {
    Source added;
    source_parse(text, ".", &added);
    Dependency **place = &project->dependencies;
    while (*place != NULL) {
        Source source;
        bool is_same = source_parse((*place)->text, ".", &source) &&
                       strcmp(source.address, added.address) == 0;
        source_free(&source);
        if (is_same) {
            delete_dependency(place);
        } else {
            place = &(*place)->next;
        }
    }
    source_free(&added);
}

// Gets the package first: only its azur.toml says its name.
static bool add(Resolution *resolution, const char *text) {
    forget_address(&resolution->project, text);
    Dependency *added = allocate(sizeof(Dependency));
    added->text = strdup(text);
    if (!require(resolution, added, ".", THIS_PROJECT)) {
        free(added->text);
        free(added);
        return false;
    }
    Source source;
    source_parse(text, ".", &source);
    added->name = strdup(find_package(resolution, source.address)->project.name);
    source_free(&source);
    added->next = resolution->project.dependencies;
    resolution->project.dependencies = added;
    return resolve(resolution) && project_set_dependency(".", added->name, text);
}

bool packages_add(const char *address) {
    Resolution resolution;
    bool success = start(&resolution);
    char *text = success ? complete_address(address) : NULL;
    success = text != NULL && add(&resolution, text);
    if (success) {
        printf("In the program: import \"pkg/%s\" as %s\n",
               resolution.project.dependencies->name, resolution.project.dependencies->name);
    }
    free(text);
    return finish(&resolution, success);
}

// Looks for the latest compatible version. A branch or a folder is simply read again.
static bool update_dependency(Resolution *resolution, Dependency *dependency) {
    Source source;
    int numbers[3];
    bool success = source_parse(dependency->text, ".", &source);
    if (success && version_parse(source.version, numbers)) {
        char *latest = source_latest(&source);
        success = latest != NULL;
        if (success) {
            char *text = with_version(dependency->text, &source, latest);
            free(dependency->text);
            dependency->text = text;
        }
        free(latest);
    }
    source_free(&source);
    for (LockedPackage *locked = resolution->locked; locked != NULL; locked = locked->next) {
        if (strcmp(locked->name, dependency->name) == 0) {
            locked->is_ignored = true;
        }
    }
    return success;
}

bool packages_update(const char *name) {
    Resolution resolution;
    bool success = start(&resolution);
    bool is_found = name == NULL;
    for (Dependency *dependency = resolution.project.dependencies;
         success && dependency != NULL; dependency = dependency->next) {
        if (name == NULL || strcmp(dependency->name, name) == 0) {
            is_found = true;
            success = update_dependency(&resolution, dependency);
        }
    }
    if (success && !is_found) {
        diagnostic_report_tool(DIAG_UNKNOWN_PACKAGE, name);
        success = false;
    }
    success = success && resolve(&resolution);
    for (const Dependency *dependency = resolution.project.dependencies;
         success && dependency != NULL; dependency = dependency->next) {
        success = project_set_dependency(".", dependency->name, dependency->text);
    }
    return finish(&resolution, success);
}

// --- azur init ---

// The name of the current folder, with what a package name allows.
static char *folder_name(void) {
    char path[PATH_MAX];
    const char *slash = getcwd(path, sizeof(path)) != NULL ? strrchr(path, '/') : NULL;
    char *name = strdup(slash != NULL ? slash + 1 : "");
    for (char *c = name; *c != '\0'; c++) {
        *c = isalnum((unsigned char)*c) ? (char)tolower((unsigned char)*c) : '-';
    }
    if (!project_is_name(name)) {
        free(name);
        name = strdup("project");
    }
    return name;
}

// Does nothing if the file already exists.
static bool create_file(const char *path, const char *text) {
    if (access(path, F_OK) == 0) {
        return true;
    }
    printf("Created %s\n", path);
    return replace_file(path, text, strlen(text)) ||
           fail(DIAG_CANNOT_WRITE_FILE, strdup(path));
}

bool packages_init(void) {
    if (access(PROJECT_FILE, F_OK) == 0) {
        return fail(DIAG_WRONG_PROJECT, strdup(PROJECT_FILE " already exists"));
    }
    char *name = folder_name();
    char *text = format_text("format = %d\n"
                             "name = \"%s\"\n"
                             "version = \"0.1.0\"\n"
                             "azur = \"%s\"\n"
                             "\n"
                             "[dependencies]\n",
                             PROJECT_FORMAT, name, AZUR_VERSION);
    bool success = create_file(PROJECT_FILE, text) &&
                   create_file("main.azr", "function main()\n  print(\"Hello!\")\nend\n") &&
                   create_file(".gitignore", "/" PACKAGES_FOLDER "/\n/main\n");
    free(name);
    free(text);
    return success;
}

// --- Check before compiling ---

PackageState packages_check(const char *project_folder, const char *name) {
    LockedPackage *packages;
    PackageState state = PACKAGE_MISSING;
    const LockedPackage *locked =
        lock_read(project_folder, &packages) ? lock_find(packages, name) : NULL;
    char *folder = format_text("%s/%s/%s", project_folder, PACKAGES_FOLDER, name);
    if (locked != NULL && is_folder(folder)) {
        char *hash = hash_tree(folder);
        bool is_intact = hash != NULL && strcmp(hash, locked->hash) == 0;
        state = is_intact ? PACKAGE_READY : PACKAGE_MODIFIED;
        free(hash);
    }
    free(folder);
    lock_free(packages);
    return state;
}
