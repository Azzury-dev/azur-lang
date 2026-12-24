// Role: the commands that manage packages, and the check of those a program imports.
// Receives: the folder of a project, with its azur.toml and its azur.lock.
// Produces: the folder pkg/, with one folder per package, and azur.lock up to date.
//
// add, remove, install and update do the same thing with a different list of dependencies:
// 1. resolve chooses the versions, in rounds. A round follows the dependencies of the project,
//    then those of the packages found, with the versions chosen by the previous round. It
//    gives the highest version asked for each address. When a round changes nothing, the
//    choice is final. The order of the dependencies therefore does not matter.
// 2. install puts the packages in their place, then the two files, by renaming. If a step
//    fails, it undoes the previous ones.
// Everything is prepared in a temporary folder, pkg/.new-XXXXXX, deleted at the end.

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
#include <sys/stat.h>
#include <unistd.h>

#define THIS_PROJECT "this project"
// Each package can ask for others: without a limit, a hostile one would never stop.
#define MAX_PACKAGES 200
// See keep_choices.
#define FREE_ROUNDS 50

// A package whose files we have. It stays until the end, even if another version is chosen.
typedef struct Package Package;
struct Package {
    Source source;
    Project project; // What its azur.toml says.
    char *commit;
    char *hash;
    char *folder; // pkg/NAME if it is already installed, otherwise in the temporary folder.
    bool is_new;
    bool is_needed;  // Reached by the current round.
    bool is_visited; // Its dependencies were followed by the current round.
    Package *next;
};

// The version asked for an address, and by whom.
typedef struct Choice Choice;
struct Choice {
    char *address;
    char *version;
    char *asked_by;
    Choice *next;
};

// A file or folder that was renamed, to be able to undo it.
typedef struct Move Move;
struct Move {
    char *from;
    char *to;
    Move *next;
};

typedef struct {
    Project project;
    LockedPackage *locked;
    int folder_lock; // Two azur at the same time would lose the changes of one of them.
    char *temporary; // NULL as long as it is not needed.
    int count;       // Number of packages obtained.
    Package *packages;
    Choice *choices; // Those of the previous round.
    Choice *asked;   // Those of the current round.
    char *conflict;  // Two incompatible versions asked by the current round, or NULL.
    Move *moves;     // The most recent first.
} Resolution;

static bool fail(DiagnosticKind kind, char *detail) {
    diagnostic_report_tool(kind, detail);
    free(detail);
    return false;
}

// --- Obtaining a package ---

static void free_packages(Package *package) {
    while (package != NULL) {
        Package *next = package->next;
        source_free(&package->source);
        project_free(&package->project);
        free(package->commit);
        free(package->hash);
        free(package->folder);
        free(package);
        package = next;
    }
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
                    format_text("%s %s has other files than before (to accept them, remove "
                                "[%s] from azur.lock)", package->source.address,
                                package->source.version, locked->name));
    }
    return true;
}

// Fills package, which only has its source.
static bool obtain(Resolution *resolution, Package *package) {
    const char *address = package->source.address;
    const LockedPackage *locked = find_locked(resolution, &package->source);
    resolution->count++;
    if (resolution->count > MAX_PACKAGES) {
        return fail(DIAG_CANNOT_FETCH, format_text("more than %d packages", MAX_PACKAGES));
    }
    if (locked != NULL && !use_installed(package, locked)) {
        return false;
    }
    if (package->folder == NULL && !download(resolution, package, locked)) {
        return false;
    }
    char *file = format_text("%s/%s", package->folder, PROJECT_FILE);
    bool is_package = access(file, F_OK) == 0;
    free(file);
    if (!is_package) {
        return fail(DIAG_CANNOT_FETCH,
                    format_text("%s has no " PROJECT_FILE ", it is not a package", address));
    }
    return project_read(package->folder, address, &package->project);
}

// The package at this address, with this version. Returns NULL after reporting an error.
static Package *find_or_obtain(Resolution *resolution, const Source *source,
                               const char *version) {
    Package **place = &resolution->packages;
    for (; *place != NULL; place = &(*place)->next) {
        if (strcmp((*place)->source.address, source->address) == 0 &&
            strcmp((*place)->source.version, version) == 0) {
            return *place;
        }
    }
    // At the end: the errors then follow the order of azur.toml.
    Package *package = allocate(sizeof(Package));
    package->source = (Source){strdup(source->address), strdup(version), source->is_folder};
    *place = package;
    return obtain(resolution, package) ? package : NULL;
}

// --- Choosing the versions ---

static void free_choices(Choice *choice) {
    while (choice != NULL) {
        Choice *next = choice->next;
        free(choice->address);
        free(choice->version);
        free(choice->asked_by);
        free(choice);
        choice = next;
    }
}

static Choice *find_choice(Choice *choice, const char *address) {
    while (choice != NULL && strcmp(choice->address, address) != 0) {
        choice = choice->next;
    }
    return choice;
}

static bool are_compatible(const char *left, const char *right) {
    int left_numbers[3];
    int right_numbers[3];
    return strcmp(left, right) == 0 ||
           (version_parse(left, left_numbers) && version_parse(right, right_numbers) &&
            version_is_compatible(left_numbers, right_numbers));
}

static bool is_higher(const char *left, const char *right) {
    int left_numbers[3];
    int right_numbers[3];
    return version_parse(left, left_numbers) && version_parse(right, right_numbers) &&
           version_compare(left_numbers, right_numbers) > 0;
}

// who asks for source. A conflict is only reported at the end: one of the two may be asked by
// a version that will not be kept.
static void ask(Resolution *resolution, const Source *source, const char *who) {
    Choice *choice = find_choice(resolution->asked, source->address);
    if (choice == NULL) {
        choice = allocate(sizeof(Choice));
        choice->address = strdup(source->address);
        choice->version = strdup(source->version);
        choice->asked_by = strdup(who);
        choice->next = resolution->asked;
        resolution->asked = choice;
        return;
    }
    if (!are_compatible(choice->version, source->version) && resolution->conflict == NULL) {
        resolution->conflict =
            format_text("%s asks for %s %s, but %s asks for %s", choice->asked_by,
                        source->address, choice->version, who, source->version);
    }
    if (is_higher(source->version, choice->version)) {
        free(choice->version);
        free(choice->asked_by);
        choice->version = strdup(source->version);
        choice->asked_by = strdup(who);
    }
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

// name is NULL for azur add, which does not know it yet.
static bool check_name(const Package *package, const char *name) {
    if (name == NULL || strcmp(package->project.name, name) == 0) {
        return true;
    }
    return fail(DIAG_PACKAGE_NAME,
                format_text("%s is called \"%s\" in its azur.toml, not \"%s\"",
                            package->source.address, package->project.name, name));
}

// The dependencies of who. Those that the previous round did not know wait for the next one,
// which will know their version.
static bool follow(Resolution *resolution, const Dependency *dependency, const char *base,
                   const char *who) {
    bool success = true;
    for (; success && dependency != NULL; dependency = dependency->next) {
        Source source;
        success = read_source(dependency->text, base, who, &source);
        const Choice *chosen =
            success ? find_choice(resolution->choices, source.address) : NULL;
        if (success) {
            ask(resolution, &source, who);
        }
        if (chosen != NULL) {
            Package *package = find_or_obtain(resolution, &source, chosen->version);
            success = package != NULL && check_name(package, dependency->name);
            if (success) {
                package->is_needed = true;
            }
        }
        source_free(&source);
    }
    return success;
}

static Package *next_to_visit(const Resolution *resolution) {
    Package *package = resolution->packages;
    while (package != NULL && (!package->is_needed || package->is_visited)) {
        package = package->next;
    }
    return package;
}

static bool do_round(Resolution *resolution) {
    free_choices(resolution->asked);
    free(resolution->conflict);
    resolution->asked = NULL;
    resolution->conflict = NULL;
    for (Package *package = resolution->packages; package != NULL; package = package->next) {
        package->is_needed = false;
        package->is_visited = false;
    }
    bool success = follow(resolution, resolution->project.dependencies, ".", THIS_PROJECT);
    Package *package;
    while (success && (package = next_to_visit(resolution)) != NULL) {
        package->is_visited = true;
        const char *base = package->source.is_folder ? package->source.address : NULL;
        success = follow(resolution, package->project.dependencies, base,
                         package->project.name);
    }
    return success;
}

// a 1.0.0 asks for b, which asks for a 1.1.0, which no longer needs b: nobody asks for a 1.1.0
// any more, and the rounds would alternate forever. After FREE_ROUNDS, a version that was
// chosen stays chosen.
static void keep_choices(Resolution *resolution) {
    for (const Choice *choice = resolution->choices; choice != NULL; choice = choice->next) {
        Source source = {choice->address, choice->version, false};
        ask(resolution, &source, choice->asked_by);
    }
}

static bool includes(Choice *choices, const Choice *others) {
    for (; others != NULL; others = others->next) {
        const Choice *same = find_choice(choices, others->address);
        if (same == NULL || strcmp(same->version, others->version) != 0) {
            return false;
        }
    }
    return true;
}

// Two packages would need the same folder.
static bool check_unique_names(const Resolution *resolution) {
    for (const Package *left = resolution->packages; left != NULL; left = left->next) {
        for (const Package *right = left->next; right != NULL; right = right->next) {
            if (left->is_needed && right->is_needed &&
                strcmp(left->project.name, right->project.name) == 0) {
                return fail(DIAG_PACKAGE_NAME,
                            format_text("%s and %s are both called \"%s\"",
                                        right->source.address, left->source.address,
                                        left->project.name));
            }
        }
    }
    return true;
}

// The packages to install are then those marked is_needed.
static bool resolve(Resolution *resolution) {
    for (int round = 0; round <= MAX_PACKAGES; round++) {
        if (!do_round(resolution)) {
            return false;
        }
        if (round >= FREE_ROUNDS) {
            keep_choices(resolution);
        }
        if (includes(resolution->asked, resolution->choices) &&
            includes(resolution->choices, resolution->asked)) {
            if (resolution->conflict != NULL) {
                return fail(DIAG_PACKAGE_CONFLICT, strdup(resolution->conflict));
            }
            return check_unique_names(resolution);
        }
        free_choices(resolution->choices);
        resolution->choices = resolution->asked;
        resolution->asked = NULL;
    }
    return fail(DIAG_PACKAGE_CONFLICT, strdup("the packages never agree"));
}

// --- Installing ---

// Notes what was renamed, if it succeeded. Takes from and to.
static bool note_move(Resolution *resolution, bool success, char *from, char *to) {
    if (!success) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, to);
        free(from);
        free(to);
        return false;
    }
    Move *move = allocate(sizeof(Move));
    *move = (Move){from, to, resolution->moves};
    resolution->moves = move;
    return true;
}

static bool move(Resolution *resolution, char *from, char *to) {
    return note_move(resolution, rename(from, to) == 0, from, to);
}

// Gives a second name to a file, which the new one then replaces at once: even if the computer
// stops here, the file exists. To undo it is to rename, as for move.
static bool set_aside(Resolution *resolution, const char *name) {
    char *old = format_text("%s/old-%s", resolution->temporary, name);
    return note_move(resolution, link(name, old) == 0, strdup(name), old);
}

static void forget_moves(Resolution *resolution, bool must_undo) {
    while (resolution->moves != NULL) {
        Move *move = resolution->moves;
        if (must_undo) {
            rename(move->to, move->from);
        }
        resolution->moves = move->next;
        free(move->from);
        free(move->to);
        free(move);
    }
}

static bool exists(const char *path) {
    struct stat status;
    return lstat(path, &status) == 0; // Unlike access, sees a link that leads nowhere.
}

// Puts pkg/NAME aside. We only touch what azur installed and nobody modified.
static bool take_away(Resolution *resolution, const char *name) {
    char *folder = format_text("%s/%s", PACKAGES_FOLDER, name);
    if (!exists(folder)) {
        free(folder);
        return true;
    }
    const LockedPackage *locked = lock_find(resolution->locked, name);
    char *hash = locked != NULL ? hash_tree(folder) : NULL;
    bool is_ours = hash != NULL && strcmp(hash, locked->hash) == 0;
    free(hash);
    if (!is_ours) {
        fail(DIAG_PACKAGE_CHANGED, format_text("%s contains files that azur did not install "
                                               "(move or delete it)", folder));
        free(folder);
        return false;
    }
    return move(resolution, folder, format_text("%s/old-%s", resolution->temporary, name));
}

static const Package *find_needed(const Resolution *resolution, const char *name) {
    const Package *package = resolution->packages;
    while (package != NULL &&
           (!package->is_needed || strcmp(package->project.name, name) != 0)) {
        package = package->next;
    }
    return package;
}

static bool move_packages(Resolution *resolution) {
    for (const LockedPackage *locked = resolution->locked; locked != NULL;
         locked = locked->next) {
        if (find_needed(resolution, locked->name) == NULL &&
            !take_away(resolution, locked->name)) {
            return false;
        }
    }
    for (const Package *package = resolution->packages; package != NULL;
         package = package->next) {
        const char *name = package->project.name;
        if (package->is_needed && package->is_new &&
            (!take_away(resolution, name) ||
             !move(resolution, strdup(package->folder),
                   format_text("%s/%s", PACKAGES_FOLDER, name)))) {
            return false;
        }
    }
    return true;
}

// Replaces azur.toml or azur.lock, or creates it. Takes text, which can be NULL after an error.
static bool move_file(Resolution *resolution, const char *name, char *text) {
    if (text == NULL) {
        return false;
    }
    char *prepared = format_text("%s/%s", resolution->temporary, name);
    bool is_old = exists(name);
    bool success = true;
    struct stat status;
    if (is_old) {
        success = is_replaceable(name) && stat(name, &status) == 0;
    }
    success = success && replace_file(prepared, text, strlen(text)) &&
              (!is_old || chmod(prepared, status.st_mode & 07777) == 0);
    free(text);
    if (!success) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, name);
        free(prepared);
        return false;
    }
    if (is_old && !set_aside(resolution, name)) {
        free(prepared);
        return false;
    }
    return move(resolution, prepared, strdup(name));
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

static char *new_lock_text(const Resolution *resolution) {
    LockedPackage *installed = NULL;
    for (const Package *package = resolution->packages; package != NULL;
         package = package->next) {
        if (package->is_needed) {
            insert_sorted(&installed, lock_package(package));
        }
    }
    char *text = lock_text(installed);
    lock_free(installed);
    return text;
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

// Everything changes, or nothing.
static bool install(Resolution *resolution) {
    const Dependency *dependencies = resolution->project.dependencies;
    bool success =
        create_temporary(resolution) && move_packages(resolution) &&
        move_file(resolution, LOCK_FILE, new_lock_text(resolution)) &&
        move_file(resolution, PROJECT_FILE, project_replace_dependencies(".", dependencies));
    forget_moves(resolution, !success);
    for (const Package *package = resolution->packages; success && package != NULL;
         package = package->next) {
        if (package->is_needed) {
            print_package(package);
        }
    }
    return success;
}

// --- Commands ---

// The caller must call finish in every case.
static bool start(Resolution *resolution) {
    memset(resolution, 0, sizeof(*resolution));
    resolution->folder_lock = -1;
    if (access(PROJECT_FILE, F_OK) != 0) {
        diagnostic_report_tool(DIAG_NO_PROJECT, NULL);
        return false;
    }
    resolution->folder_lock = lock_folder(".");
    if (resolution->folder_lock < 0) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, ".");
        return false;
    }
    set_signals_delayed(true); // Until the temporary folder is deleted.
    if (is_folder(PACKAGES_FOLDER)) {
        remove_all(PACKAGES_FOLDER, ".new-"); // Left by an azur that was killed.
    }
    return project_read(".", ".", &resolution->project) && lock_read(".", &resolution->locked);
}

static bool finish(Resolution *resolution, bool success) {
    if (resolution->temporary != NULL) {
        if (!remove_tree(resolution->temporary)) {
            diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, resolution->temporary);
        }
        rmdir(PACKAGES_FOLDER); // Only succeeds if it is empty.
    }
    free_packages(resolution->packages);
    free_choices(resolution->choices);
    free_choices(resolution->asked);
    free(resolution->conflict);
    project_free(&resolution->project);
    lock_free(resolution->locked);
    free(resolution->temporary);
    unlock_folder(resolution->folder_lock);
    set_signals_delayed(false);
    return success;
}

bool packages_install(void) {
    Resolution resolution;
    bool success = start(&resolution) && resolve(&resolution) && install(&resolution);
    return finish(&resolution, success);
}

static void delete_dependency(Dependency **place) {
    Dependency *dependency = *place;
    *place = dependency->next;
    free(dependency->name);
    free(dependency->text);
    free(dependency);
}

static Dependency **find_dependency(Project *project, const char *name) {
    Dependency **place = &project->dependencies;
    while (*place != NULL && strcmp((*place)->name, name) != 0) {
        place = &(*place)->next;
    }
    return place;
}

bool packages_remove(const char *name) {
    Resolution resolution;
    bool success = start(&resolution);
    if (success) {
        Dependency **place = find_dependency(&resolution.project, name);
        if (*place != NULL) {
            delete_dependency(place);
            success = resolve(&resolution) && install(&resolution);
        } else {
            diagnostic_report_tool(DIAG_UNKNOWN_PACKAGE, name);
            success = false;
        }
    }
    return finish(&resolution, success);
}

// text with this version in place of its own. source is what text says.
static char *with_version(const char *text, const Source *source, const char *version) {
    size_t length = source->version[0] != '\0' ? (size_t)(strrchr(text, '@') - text)
                                               : strlen(text);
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
static void forget_address(Project *project, const char *address) {
    Dependency **place = &project->dependencies;
    while (*place != NULL) {
        Source source;
        bool is_same = source_parse((*place)->text, ".", &source) &&
                       strcmp(source.address, address) == 0;
        source_free(&source);
        if (is_same) {
            delete_dependency(place);
        } else {
            place = &(*place)->next;
        }
    }
}

// Only the azur.toml of the package says its name: until then, the dependency has none.
static bool name_dependency(Resolution *resolution, Dependency *added, const char *address) {
    const Package *package = resolution->packages;
    while (!package->is_needed || strcmp(package->source.address, address) != 0) {
        package = package->next; // resolve has succeeded: it is there.
    }
    const char *name = package->project.name;
    for (const Dependency *other = added->next; other != NULL; other = other->next) {
        if (strcmp(other->name, name) == 0) {
            return fail(DIAG_PACKAGE_NAME,
                        format_text("another package is already called \"%s\"", name));
        }
    }
    added->name = strdup(name);
    return true;
}

// A name can contain -, but not the name of a module in a program.
static void print_import(const char *name) {
    printf("In the program: import \"pkg/%s\" as ", name);
    for (const char *c = name; *c != '\0'; c++) {
        putchar(*c == '-' ? '_' : *c);
    }
    putchar('\n');
}

bool packages_add(const char *address) {
    Resolution resolution;
    bool success = start(&resolution);
    char *text = success ? complete_address(address) : NULL;
    success = text != NULL;
    if (success) {
        Source source;
        source_parse(text, ".", &source);
        forget_address(&resolution.project, source.address);
        Dependency *added = allocate(sizeof(Dependency));
        added->text = text;
        added->next = resolution.project.dependencies;
        resolution.project.dependencies = added;
        success = resolve(&resolution) &&
                  name_dependency(&resolution, added, source.address) && install(&resolution);
        if (success) {
            print_import(added->name);
        }
        source_free(&source);
    }
    return finish(&resolution, success);
}

// Looks for the latest compatible version. Returns false after reporting an error.
static bool update_dependency(Dependency *dependency) {
    Source source;
    int numbers[3];
    bool success = source_parse(dependency->text, ".", &source);
    if (success && version_parse(source.version, numbers)) {
        char *latest = source_latest(&source);
        success = latest != NULL;
        if (success && is_higher(latest, source.version)) {
            char *text = with_version(dependency->text, &source, latest);
            free(dependency->text);
            dependency->text = text;
        }
        free(latest);
    }
    source_free(&source);
    return success;
}

// A branch or a folder is read again. The files of a version like 1.2.0 must never change: it
// stays locked. Returns false if azur.lock does not know this name. NULL: all of them.
static bool unlock(LockedPackage *locked, const char *name) {
    bool is_found = name == NULL;
    int numbers[3];
    for (; locked != NULL; locked = locked->next) {
        if (name == NULL || strcmp(locked->name, name) == 0) {
            is_found = true;
            locked->is_ignored = !version_parse(locked->version, numbers);
        }
    }
    return is_found;
}

bool packages_update(const char *name) {
    Resolution resolution;
    bool success = start(&resolution);
    bool is_found = success && unlock(resolution.locked, name);
    for (Dependency *dependency = resolution.project.dependencies;
         success && dependency != NULL; dependency = dependency->next) {
        if (name == NULL || strcmp(dependency->name, name) == 0) {
            is_found = true;
            success = update_dependency(dependency);
        }
    }
    if (success && !is_found) {
        diagnostic_report_tool(DIAG_UNKNOWN_PACKAGE, name);
        success = false;
    }
    success = success && resolve(&resolution) && install(&resolution);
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
