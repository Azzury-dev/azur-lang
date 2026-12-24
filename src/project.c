// Role: read and write azur.toml, which describes a project, and azur.lock, which notes what
//       is installed.
// Receives: the folder of the project.
// Produces: a Project, or a list of LockedPackage.
//
// Reading has two steps: each line becomes a Setting, without knowing what it means, then
// project_read and lock_read look for those they know. An unknown one is an error: it is
// probably a typing mistake.

// Makes strndup, strchrnul and open_memstream visible.
#define _GNU_SOURCE

#include "project.h"

#include "diagnostic.h"
#include "files.h"
#include "memory.h"
#include "version.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
    return reader->next > start ? strndup(start, (size_t)(reader->next - start)) : NULL;
}

// After the opening quote. Returns NULL if the closing one is missing.
static char *read_text(Reader *reader) {
    const char *start = reader->next;
    while (*reader->next != '"' && *reader->next != '\\' &&
           (unsigned char)*reader->next >= ' ') {
        reader->next++;
    }
    size_t length = (size_t)(reader->next - start);
    return match(reader, '"') ? strndup(start, length) : NULL;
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
    add_setting(reader, name, strndup(start, (size_t)(reader->next - start)),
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

static bool read_settings(const char *path, Setting **settings) {
    char *text = read_file(path, NULL);
    if (text == NULL) {
        diagnostic_report_tool(DIAG_CANNOT_READ_FILE, path);
        return false;
    }
    bool success = parse_settings(path, text, settings) && check_format(path, *settings);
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
        if (setting->section[0] == '\0' && strcmp(setting->name, texts[i].name) == 0 &&
            setting->kind == SETTING_TEXT) {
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

bool project_read(const char *folder, Project *project) {
    memset(project, 0, sizeof(*project));
    char *path = format_text("%s/%s", folder, PROJECT_FILE);
    Setting *settings = NULL;
    bool success = read_settings(path, &settings);
    const Setting *setting = settings != NULL ? settings->next : NULL; // Without format.
    for (; success && setting != NULL; setting = setting->next) {
        success = use_setting(path, project, setting);
    }
    success = success && check_project(path, project);
    free_settings(settings);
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

// --- Changing a dependency ---

// Does this line give a value to name?
static bool defines(const char *line, const char *name) {
    Reader reader = {.next = line};
    char *found = read_name(&reader);
    bool result = found != NULL && strcmp(found, name) == 0;
    free(found);
    return result;
}

static bool is_dependencies_line(const char *line) {
    Reader reader = {.next = line};
    return match(&reader, '[') && defines(reader.next, "dependencies");
}

static bool is_section_line(const char *line) {
    Reader reader = {.next = line};
    return match(&reader, '[');
}

// Copies text into output with the new dependency, just under [dependencies].
static void copy_with_dependency(char *text, FILE *output, const char *name,
                                 const char *value) {
    bool in_dependencies = false;
    bool is_written = value == NULL;
    char *line = text;
    while (*line != '\0') {
        char *end = strchrnul(line, '\n');
        char *next = *end == '\n' ? end + 1 : end;
        *end = '\0';
        bool is_section = is_section_line(line);
        in_dependencies = is_section ? is_dependencies_line(line) : in_dependencies;
        if (is_section || !in_dependencies || !defines(line, name)) {
            fprintf(output, "%s\n", line);
        }
        if (in_dependencies && !is_written) {
            fprintf(output, "%s = \"%s\"\n", name, value);
            is_written = true;
        }
        line = next;
    }
    if (!is_written) {
        fprintf(output, "\n[dependencies]\n%s = \"%s\"\n", name, value);
    }
}

bool project_set_dependency(const char *folder, const char *name, const char *text) {
    char *path = format_text("%s/%s", folder, PROJECT_FILE);
    char *old = read_file(path, NULL);
    bool success = false;
    if (old != NULL) {
        char *new = NULL;
        size_t length = 0;
        FILE *output = open_memstream(&new, &length);
        copy_with_dependency(old, output, name, text);
        fclose(output);
        success = replace_file(path, new, length);
        free(new);
    }
    if (!success) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, path);
    }
    free(old);
    free(path);
    return success;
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
    if (access(path, F_OK) != 0) {
        free(path);
        return true;
    }
    Setting *settings = NULL;
    bool success = read_settings(path, &settings);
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

bool lock_write(const char *folder, const LockedPackage *packages) {
    char *path = format_text("%s/%s", folder, LOCK_FILE);
    char *text = NULL;
    size_t length = 0;
    FILE *output = open_memstream(&text, &length);
    fprintf(output, "# Written by azur: do not change it. Keep it with the project.\n"
                    "format = %d\n", PROJECT_FORMAT);
    for (const LockedPackage *package = packages; package != NULL; package = package->next) {
        fprintf(output,
                "\n[%s]\naddress = \"%s\"\nversion = \"%s\"\ncommit = \"%s\"\nhash = \"%s\"\n",
                package->name, package->address, package->version, package->commit,
                package->hash);
    }
    fclose(output);
    bool success = replace_file(path, text, length);
    if (!success) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, path);
    }
    free(text);
    free(path);
    return success;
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
