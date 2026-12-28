// Role: read and write azur.toml, which describes a project, and azur.lock, which notes what
//       is installed.
// Receives: the folder of the project.
// Produces: a Project, or a list of LockedPackage.
//
// Reading has two steps: each line becomes a Setting, without knowing what it means, then
// project_read and lock_read look for those they know. An unknown one is an error: it is
// probably a typing mistake.

// Makes strdup visible.
#define _POSIX_C_SOURCE 200809L

#include "project.h"

#include "diagnostic.h"
#include "files.h"
#include "memory.h"
#include "system.h"
#include "version.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- Settings ---

typedef enum { SETTING_TEXT, SETTING_NUMBER, SETTING_LIST } SettingKind;

// name = value. An element of a list is a Setting of its own.
typedef struct Setting Setting;
struct Setting {
    char *section; // Empty before the first section.
    char *name;
    char *value; // Without its quotes.
    SettingKind kind;
    int line;
    Setting *next;
};

typedef struct {
    const char *path;
    const char *next; // What remains of the current line.
    int line;
    char *section;
    Setting *first;
    Setting **last;
} Reader;

static bool fail_at(const char *path, int line, const char *message) {
    char *detail = format_text("%s:%d: %s", path, line, message);
    diagnostic_report_tool(DIAG_WRONG_PROJECT, detail);
    free(detail);
    return false;
}

static bool fail(const Reader *reader, const char *message) {
    return fail_at(reader->path, reader->line, message);
}

static bool is_name_character(char c) {
    return isalnum((unsigned char)c) || c == '_' || c == '-';
}

static void skip_spaces(Reader *reader) {
    while (*reader->next == ' ' || *reader->next == '\t' || *reader->next == '\r') {
        reader->next++;
    }
}

static bool match(Reader *reader, char c) {
    skip_spaces(reader);
    if (*reader->next != c) {
        return false;
    }
    reader->next++;
    return true;
}

// Returns NULL if there is no name here.
static char *read_name(Reader *reader) {
    skip_spaces(reader);
    const char *start = reader->next;
    while (is_name_character(*reader->next)) {
        reader->next++;
    }
    return reader->next > start ? copy_start(start, (size_t)(reader->next - start)) : NULL;
}

// After the opening quote. Returns NULL if the closing one is missing.
static char *read_text(Reader *reader) {
    const char *start = reader->next;
    while (*reader->next != '"' && *reader->next != '\\' &&
           (unsigned char)*reader->next >= ' ') {
        reader->next++;
    }
    size_t length = (size_t)(reader->next - start);
    return match(reader, '"') ? copy_start(start, length) : NULL;
}

// Takes value.
static void add_setting(Reader *reader, const char *name, char *value, SettingKind kind) {
    Setting *setting = allocate(sizeof(Setting));
    setting->section = strdup(reader->section);
    setting->name = strdup(name);
    setting->value = value;
    setting->kind = kind;
    setting->line = reader->line;
    *reader->last = setting;
    reader->last = &setting->next;
}

static bool read_list(Reader *reader, const char *name) {
    while (!match(reader, ']')) {
        char *text = match(reader, '"') ? read_text(reader) : NULL;
        if (text == NULL) {
            return fail(reader, "expected a list on one line, like [\"curl\"]");
        }
        add_setting(reader, name, text, SETTING_LIST);
        if (!match(reader, ',') && *reader->next != ']') {
            return fail(reader, "expected ',' or ']'");
        }
    }
    return true;
}

static bool read_value(Reader *reader, const char *name) {
    if (match(reader, '[')) {
        return read_list(reader, name);
    }
    if (match(reader, '"')) {
        char *text = read_text(reader);
        if (text == NULL) {
            return fail(reader, "expected a text between double quotes, without \\");
        }
        add_setting(reader, name, text, SETTING_TEXT);
        return true;
    }
    const char *start = reader->next;
    while (isdigit((unsigned char)*reader->next)) {
        reader->next++;
    }
    if (reader->next == start) {
        return fail(reader, "expected a text between double quotes, a number or a list");
    }
    add_setting(reader, name, copy_start(start, (size_t)(reader->next - start)),
                SETTING_NUMBER);
    return true;
}

static bool is_defined(const Reader *reader, const char *name) {
    for (const Setting *setting = reader->first; setting != NULL; setting = setting->next) {
        if (strcmp(setting->section, reader->section) == 0 &&
            strcmp(setting->name, name) == 0) {
            return true;
        }
    }
    return false;
}

// [section], name = value, or nothing. The rest of the line can be a comment.
static bool read_line(Reader *reader) {
    bool success = true;
    bool is_section = match(reader, '[');
    char *name = read_name(reader);
    if (is_section) {
        success = (name != NULL && match(reader, ']')) || fail(reader, "expected [section]");
        if (success) {
            free(reader->section);
            reader->section = strdup(name);
        }
    } else if (name != NULL) {
        success = !is_defined(reader, name) || fail(reader, "this name is already defined");
        success = success && (match(reader, '=') || fail(reader, "expected name = value"));
        success = success && read_value(reader, name);
    }
    free(name);
    skip_spaces(reader);
    bool is_finished = *reader->next == '\0' || *reader->next == '#';
    return success && (is_finished || fail(reader, "unexpected text at the end of the line"));
}

static void free_settings(Setting *setting) {
    while (setting != NULL) {
        Setting *next = setting->next;
        free(setting->section);
        free(setting->name);
        free(setting->value);
        free(setting);
        setting = next;
    }
}

// The caller must free settings, even after an error.
static bool parse_settings(const char *path, char *text, Setting **settings) {
    Reader reader = {.path = path, .section = strdup(""), .last = &reader.first};
    bool success = true;
    char *line = text;
    while (success && line != NULL) {
        char *end = strchr(line, '\n');
        if (end != NULL) {
            *end = '\0';
        }
        reader.next = line;
        reader.line++;
        success = read_line(&reader);
        line = end != NULL ? end + 1 : NULL;
    }
    free(reader.section);
    *settings = reader.first;
    return success;
}

// format must come first: the meaning of the rest depends on it.
static bool check_format(const char *path, const Setting *first) {
    if (first == NULL || first->section[0] != '\0' || strcmp(first->name, "format") != 0 ||
        first->kind != SETTING_NUMBER) {
        return fail_at(path, 1, "the file must start with format = 1");
    }
    if (strtol(first->value, NULL, 10) > PROJECT_FORMAT) {
        return fail_at(path, first->line, "written for a newer version of azur, update azur");
    }
    return true;
}

// shown is what the errors print in place of path.
static bool read_settings(const char *path, const char *shown, Setting **settings) {
    size_t length;
    char *text = read_file(path, &length);
    if (text == NULL) {
        diagnostic_report_tool(DIAG_CANNOT_READ_FILE, shown);
        return false;
    }
    bool success = strlen(text) == length || fail_at(shown, 1, "this is not a text file");
    success = success && parse_settings(shown, text, settings) &&
              check_format(shown, *settings);
    free(text);
    return success;
}

// --- azur.toml ---

bool project_is_name(const char *name) {
    if (name[0] < 'a' || name[0] > 'z' || strlen(name) > 64) {
        return false;
    }
    for (const char *c = name; *c != '\0'; c++) {
        if (!is_name_character(*c) || isupper((unsigned char)*c)) {
            return false;
        }
    }
    return true;
}

static void add_dependency(Project *project, const Setting *setting) {
    Dependency *dependency = allocate(sizeof(Dependency));
    dependency->name = strdup(setting->name);
    dependency->text = strdup(setting->value);
    Dependency **last = &project->dependencies;
    while (*last != NULL) {
        last = &(*last)->next;
    }
    *last = dependency;
}

static void add_library(Project *project, const Setting *setting) {
    CLibrary *library = allocate(sizeof(CLibrary));
    library->name = strdup(setting->value);
    library->next = project->libraries;
    project->libraries = library;
}

// Stores setting in its place. Returns false after reporting an error.
static bool use_setting(const char *path, Project *project, const Setting *setting) {
    if (strcmp(setting->section, "dependencies") == 0) {
        if (!project_is_name(setting->name) || setting->kind != SETTING_TEXT) {
            return fail_at(path, setting->line,
                           "expected name = \"address@version\", with a name in small letters");
        }
        add_dependency(project, setting);
        return true;
    }
    if (setting->section[0] == '\0' && strcmp(setting->name, "c_libraries") == 0 &&
        setting->kind == SETTING_LIST) {
        add_library(project, setting);
        return true;
    }
    const struct {
        const char *name;
        char **place;
    } texts[] = {{"name", &project->name},
                 {"version", &project->version},
                 {"azur", &project->azur}};
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        if (setting->section[0] == '\0' && strcmp(setting->name, texts[i].name) == 0) {
            if (setting->kind != SETTING_TEXT) {
                return fail_at(path, setting->line, "expected a text between double quotes");
            }
            *texts[i].place = strdup(setting->value);
            return true;
        }
    }
    return fail_at(path, setting->line,
                   "unknown setting (possible: name, version, azur, c_libraries, "
                   "and [dependencies])");
}

static bool check_project(const char *path, const Project *project) {
    if (project->name == NULL || !project_is_name(project->name)) {
        return fail_at(path, 1, "name is missing, or is not in small letters, digits, - and _");
    }
    if (project->version == NULL) {
        return fail_at(path, 1, "version is missing");
    }
    int needed[3];
    int current[3];
    if (project->azur == NULL) {
        return true;
    }
    if (!version_parse(project->azur, needed)) {
        return fail_at(path, 1, "azur must be a version, like \"0.6.0\"");
    }
    version_parse(AZUR_VERSION, current);
    if (version_compare(needed, current) > 0) {
        char *message = format_text("needs azur %s, this one is %s", project->azur,
                                    AZUR_VERSION);
        fail_at(path, 1, message);
        free(message);
        return false;
    }
    return true;
}

bool project_read(const char *folder, const char *shown, Project *project) {
    memset(project, 0, sizeof(*project));
    char *path = format_text("%s/%s", folder, PROJECT_FILE);
    char *shown_path = format_text("%s/%s", shown, PROJECT_FILE);
    Setting *settings = NULL;
    bool success = read_settings(path, shown_path, &settings);
    const Setting *setting = settings != NULL ? settings->next : NULL; // Without format.
    for (; success && setting != NULL; setting = setting->next) {
        success = use_setting(shown_path, project, setting);
    }
    success = success && check_project(shown_path, project);
    free_settings(settings);
    free(shown_path);
    free(path);
    return success;
}

void project_free(Project *project) {
    while (project->dependencies != NULL) {
        Dependency *next = project->dependencies->next;
        free(project->dependencies->name);
        free(project->dependencies->text);
        free(project->dependencies);
        project->dependencies = next;
    }
    while (project->libraries != NULL) {
        CLibrary *next = project->libraries->next;
        free(project->libraries->name);
        free(project->libraries);
        project->libraries = next;
    }
    free(project->name);
    free(project->version);
    free(project->azur);
}

// --- Changing the dependencies ---

// The name defined by this line of [dependencies], or NULL. The caller must free it.
static char *defined_name(const char *line) {
    Reader reader = {.next = line};
    return read_name(&reader);
}

static bool is_section_line(const char *line) {
    Reader reader = {.next = line};
    return match(&reader, '[');
}

static bool is_dependencies_line(const char *line) {
    Reader reader = {.next = line};
    char *name = match(&reader, '[') ? read_name(&reader) : NULL;
    bool result = name != NULL && strcmp(name, "dependencies") == 0;
    free(name);
    return result;
}

// Copies a line name = "text" # comment with its new text, or drops it if the dependency no
// longer exists. The file has already been read: its lines are well written.
static void copy_dependency(FILE *output, const char *line, const char *name,
                            const Dependency *dependencies) {
    while (dependencies != NULL && strcmp(dependencies->name, name) != 0) {
        dependencies = dependencies->next;
    }
    if (dependencies == NULL) {
        return;
    }
    const char *start = strchr(line, '"') + 1;
    const char *end = strchr(start, '"');
    fprintf(output, "%.*s%s%s\n", (int)(start - line), line, dependencies->text, end);
}

static void write_new_dependencies(FILE *output, const Dependency *dependency,
                                   const Dependency *old) {
    for (; dependency != NULL; dependency = dependency->next) {
        const Dependency *same = old;
        while (same != NULL && strcmp(same->name, dependency->name) != 0) {
            same = same->next;
        }
        if (same == NULL) {
            fprintf(output, "%s = \"%s\"\n", dependency->name, dependency->text);
        }
    }
}

// The new dependencies go just under [dependencies], the others stay where they are.
static void copy_with_dependencies(char *text, FILE *output, const Dependency *dependencies,
                                   const Dependency *old) {
    bool in_dependencies = false;
    bool has_section = false;
    char *line = text;
    while (*line != '\0') {
        char *end = line + strcspn(line, "\n");
        char *next = *end == '\n' ? end + 1 : end;
        *end = '\0';
        bool is_section = is_section_line(line);
        in_dependencies = is_section ? is_dependencies_line(line) : in_dependencies;
        char *name = in_dependencies && !is_section ? defined_name(line) : NULL;
        if (name != NULL) {
            copy_dependency(output, line, name, dependencies);
        } else {
            fprintf(output, "%s\n", line);
        }
        free(name);
        if (is_section && in_dependencies && !has_section) {
            write_new_dependencies(output, dependencies, old);
            has_section = true;
        }
        line = next;
    }
    if (!has_section && dependencies != NULL) {
        fputs("\n[dependencies]\n", output);
        write_new_dependencies(output, dependencies, old);
    }
}

char *project_replace_dependencies(const char *folder, const Dependency *dependencies) {
    Project old;
    char *path = format_text("%s/%s", folder, PROJECT_FILE);
    char *text = project_read(folder, folder, &old) ? read_file(path, NULL) : NULL;
    char *new_text = NULL;
    if (text != NULL) {
        bool is_crlf = uses_crlf(text);
        TextStream output;
        system_open_text(&output);
        copy_with_dependencies(text, output.stream, dependencies, old.dependencies);
        system_close_text(&output);
        new_text = copy_with_line_ends(output.text, &output.length, is_crlf);
        free(output.text);
    }
    project_free(&old);
    free(text);
    free(path);
    return new_text;
}

// --- azur.lock ---

// The package of this section, created if needed at the end of the list.
static LockedPackage *locked_section(LockedPackage **packages, const char *name) {
    while (*packages != NULL) {
        if (strcmp((*packages)->name, name) == 0) {
            return *packages;
        }
        packages = &(*packages)->next;
    }
    *packages = allocate(sizeof(LockedPackage));
    (*packages)->name = strdup(name);
    return *packages;
}

static bool use_locked_setting(const char *path, LockedPackage **packages,
                               const Setting *setting) {
    if (project_is_name(setting->section) && setting->kind == SETTING_TEXT) {
        LockedPackage *package = locked_section(packages, setting->section);
        const struct {
            const char *name;
            char **place;
        } texts[] = {{"address", &package->address},
                     {"version", &package->version},
                     {"commit", &package->commit},
                     {"hash", &package->hash}};
        for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
            if (strcmp(setting->name, texts[i].name) == 0) {
                *texts[i].place = strdup(setting->value);
                return true;
            }
        }
    }
    return fail_at(path, setting->line, "unknown line, only azur writes this file");
}

static bool is_complete(const LockedPackage *package) {
    return package->address != NULL && package->version != NULL && package->commit != NULL &&
           package->hash != NULL;
}

bool lock_read(const char *folder, LockedPackage **packages) {
    *packages = NULL;
    char *path = format_text("%s/%s", folder, LOCK_FILE);
    if (!system_exists(path)) {
        free(path);
        return true;
    }
    Setting *settings = NULL;
    bool success = read_settings(path, path, &settings);
    const Setting *setting = settings != NULL ? settings->next : NULL; // Without format.
    for (; success && setting != NULL; setting = setting->next) {
        success = use_locked_setting(path, packages, setting);
    }
    for (const LockedPackage *package = *packages; success && package != NULL;
         package = package->next) {
        success = is_complete(package) || fail_at(path, 1, "a package is incomplete");
    }
    free_settings(settings);
    free(path);
    return success;
}

char *lock_text(const LockedPackage *packages) {
    TextStream output;
    system_open_text(&output);
    fprintf(output.stream, "# Written by azur: do not change it. Keep it with the project.\n"
                    "format = %d\n", PROJECT_FORMAT);
    for (const LockedPackage *package = packages; package != NULL; package = package->next) {
        fprintf(output.stream,
                "\n[%s]\naddress = \"%s\"\nversion = \"%s\"\ncommit = \"%s\"\nhash = \"%s\"\n",
                package->name, package->address, package->version, package->commit,
                package->hash);
    }
    system_close_text(&output);
    return output.text;
}

const LockedPackage *lock_find(const LockedPackage *packages, const char *name) {
    while (packages != NULL && strcmp(packages->name, name) != 0) {
        packages = packages->next;
    }
    return packages;
}

void lock_free(LockedPackage *package) {
    while (package != NULL) {
        LockedPackage *next = package->next;
        free(package->name);
        free(package->address);
        free(package->version);
        free(package->commit);
        free(package->hash);
        free(package);
        package = next;
    }
}
