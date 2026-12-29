// Role: load all the files of a program.
// Receives: the path of the main file and that of the library.
// Produces: a Program where each Module is read, in the order they must be processed.
//
// Each import of a file is loaded just before it in the list, with the same
// function. A file imported in several places is read only once.

// Makes strdup visible.
#define _POSIX_C_SOURCE 200809L

#include "modules.h"

#include "files.h"
#include "memory.h"
#include "packages.h"
#include "parser.h"
#include "project.h"
#include "system.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- Project ---

// The folder of azur.toml: that of the main file, or the first one above it. NULL if there is
// none: the program is not a project. The caller must free the result.
static char *find_project_folder(const char *main_path) {
    const char *slash = strrchr(main_path, '/');
    char *folder = slash != NULL ? copy_start(main_path, (size_t)(slash - main_path) + 1)
                                 : strdup("./");
    while (true) {
        char *file = format_text("%s%s", folder, PROJECT_FILE);
        char *real = system_real_path(folder);
        bool is_found = system_exists(file);
        bool is_last = real == NULL || real[strlen(real) - 1] == '/';
        free(file);
        free(real);
        if (is_found) {
            return folder;
        }
        char *above = is_last ? NULL : format_text("%s../", folder);
        free(folder);
        folder = above;
        if (folder == NULL) {
            return NULL;
        }
    }
}

// For azur lsp, what follows is only read to help the user: the errors stay those of azur check,
// which stops at the first file that is wrong. Returns success.
static bool mute_after_failure(Diagnostics *diagnostics, bool success) {
    diagnostics->is_muted = diagnostics->is_muted || (diagnostics->is_kept && !success);
    return success;
}

// The reason was written as text. Whoever reads the JSON must also see an error.
static void report_wrong_project(Diagnostics *diagnostics) {
    if (diagnostics->json || diagnostics->is_kept) {
        SourcePosition whole_file = {diagnostics, 0, 0};
        const char *name = "azur.toml";
        diagnostic_report_source(whole_file, DIAG_UNREADABLE_PROJECT,
                                 (SourceText){name, strlen(name)});
    }
}

// Is the program made for this version of azur?
static bool check_project(Diagnostics *diagnostics, const char *folder) {
    Project project;
    bool success = project_read(folder, folder, &project);
    if (!success) {
        report_wrong_project(diagnostics);
    }
    project_free(&project);
    return success;
}

// --- Finding an imported file ---

#define LIBRARY_PREFIX "std/"
#define PACKAGE_PREFIX "pkg/"

typedef struct {
    char *path;
    char *package_folder; // See Module.
    bool is_library;
} Location;

static bool starts_with(const char *text, const char *start) {
    return strncmp(text, start, strlen(start)) == 0;
}

static bool is_loaded_package(const Program *program, const char *folder) {
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        if (module->package_folder != NULL && strcmp(module->package_folder, folder) == 0) {
            return true;
        }
    }
    return false;
}

// pkg/NAME is the file NAME.azr of the package, pkg/NAME/FILE its file FILE.azr. text is what
// follows pkg/. Returns false after reporting an error.
static bool locate_in_package(SourcePosition position, const Import *import,
                              const Program *program, const char *text, Location *location) {
    const char *slash = strchr(text, '/');
    char *name = slash != NULL ? copy_start(text, (size_t)(slash - text)) : strdup(text);
    const char *project = program->project_folder;
    PackageState state = PACKAGE_MISSING;
    if (project != NULL && project_is_name(name)) {
        location->package_folder = format_text("%s%s/%s", project, PACKAGES_FOLDER, name);
        location->path = format_text("%s/%s.azr", location->package_folder,
                                     slash != NULL ? slash + 1 : name);
        state = is_loaded_package(program, location->package_folder)
                    ? PACKAGE_READY // Already checked.
                    : packages_check(project, name);
    }
    free(name);
    if (state != PACKAGE_READY) {
        diagnostic_report_source(position,
                                 state == PACKAGE_MODIFIED ? DIAG_PACKAGE_MODIFIED
                                                           : DIAG_PACKAGE_NOT_INSTALLED,
                                 token_text(import->path));
    }
    return state == PACKAGE_READY;
}

// Follows the links: a package cannot reach another file of the computer. A missing file is
// reported later.
static bool is_inside(const char *path, const char *folder) {
    char *real_path = system_real_path(path);
    char *real_folder = system_real_path(folder);
    size_t length = real_folder != NULL ? strlen(real_folder) : 0;
    bool result = real_path == NULL ||
                  (length > 0 && strncmp(real_path, real_folder, length) == 0 &&
                   real_path[length] == '/');
    free(real_path);
    free(real_folder);
    return result;
}

// An editor opens a downloaded project before anybody has read it. On Windows, opening a path of
// another computer already sends it the name of the user, and a device can block the server.
static bool is_safe_for_editor(const char *text) {
    size_t root = system_root_length(text);
    bool is_other_computer = root == 2 && text[0] == '/';
    return !is_other_computer && system_is_harmless(text + root);
}

// Path from the folder of the importer.
static void locate_beside(const Module *importer, const char *text, Location *location) {
    const char *slash = strrchr(importer->file, '/');
    int length = slash != NULL && !system_is_absolute(text) ? (int)(slash - importer->file) + 1 : 0;
    location->path = format_text("%.*s%s.azr", length, importer->file, text);
    if (importer->package_folder != NULL) {
        location->package_folder = strdup(importer->package_folder);
    }
}

// Returns false after reporting an error. The caller must free what location contains.
static bool locate_import(SourcePosition position, const Program *program,
                          const Module *importer, const Import *import, Location *location) {
    char *text = allocate(import->path.length + 1);
    decode_string(import->path, text);
    bool success = true;
    if (starts_with(text, LIBRARY_PREFIX)) {
        if (strstr(text, "..") != NULL) { // Everything is allowed to a file of the library.
            diagnostic_report_source(position, DIAG_IMPORT_NOT_FOUND,
                                     token_text(import->path));
            success = false;
        }
        location->is_library = true;
        location->path = format_text("%s%s.azr", program->library, text);
    } else if (starts_with(text, PACKAGE_PREFIX)) {
        success = locate_in_package(position, import, program,
                                    text + strlen(PACKAGE_PREFIX), location);
    } else if (program->editor.is_tolerant && !is_safe_for_editor(text)) {
        diagnostic_report_source(position, DIAG_IMPORT_NOT_FOUND, token_text(import->path));
        success = false;
    } else {
        locate_beside(importer, text, location);
    }
    if (success && location->package_folder != NULL &&
        (!system_is_harmless(text) || !is_inside(location->path, location->package_folder))) {
        diagnostic_report_source(position, DIAG_IMPORT_OUTSIDE, token_text(import->path));
        success = false;
    }
    free(text);
    return success;
}

// --- Loading ---

// Two files open in an editor can import each other before they are on the disk.
static bool is_same_new_file(const char *first, const char *second) {
    char *left = find_real_path(first);
    char *right = find_real_path(second);
    bool result = strcmp(left, right) == 0;
    free(left);
    free(right);
    return result;
}

// The same file can be written in several ways: a, ./a, ../folder/a.
static Module *find_module(const Program *program, const char *path) {
    bool is_new = program->editor.is_tolerant && !system_exists(path);
    for (Module *module = program->modules; module != NULL; module = module->next) {
        if (is_new ? is_same_new_file(module->file, path)
                   : system_is_same_file(module->file, path)) {
            return module;
        }
    }
    return NULL;
}

static bool load_imports(Diagnostics *diagnostics, Program *program, Module *module);

// Reads module, which holds its source, then everything it imports.
static bool parse_module(Diagnostics *diagnostics, Program *program, Module *module) {
    diagnostics->file = module->file;
    module->is_loading = true;
    bool is_tolerant = program->editor.is_tolerant;
    bool success = mute_after_failure(
        diagnostics, parser_parse(diagnostics, module, &program->types, is_tolerant));
    if (success || is_tolerant) {
        success = load_imports(diagnostics, program, module) && success;
    }
    module->is_loading = false;
    return success;
}

static char *read_source(const Program *program, const char *path, size_t *length) {
    const EditorRequest *editor = &program->editor;
    return editor->read != NULL ? editor->read(editor->read_context, path, length)
                                : read_file(path, length);
}

// m is the mathematical part of the C library, present everywhere.
static bool declares_library(const Project *project, Token library) {
    size_t length = library.length - 2; // Without the quotes.
    for (const CLibrary *known = project->libraries; known != NULL; known = known->next) {
        if (strlen(known->name) == length &&
            memcmp(known->name, library.start + 1, length) == 0) {
            return true;
        }
    }
    return length == 1 && (library.start[1] == 'm' || library.start[1] == 'c');
}

// A package says in its azur.toml which C libraries it uses: whoever installs it must know.
static bool check_libraries(Diagnostics *diagnostics, const Module *module) {
    Project project = {0};
    bool success = module->package_folder == NULL ||
                   project_read(module->package_folder, module->package_folder, &project);
    if (!success) {
        report_wrong_project(diagnostics);
    }
    for (const Function *function = module->functions;
         success && module->package_folder != NULL && function != NULL;
         function = function->next) {
        if (ast_is_extern(function) && !declares_library(&project, function->library)) {
            SourcePosition position = {diagnostics, function->library.line,
                                       function->library.column};
            diagnostic_report_source(position, DIAG_LIBRARY_NOT_DECLARED,
                                     token_text(function->library));
            success = false;
        }
    }
    project_free(&project);
    return success;
}

// Reads a file met for the first time. Takes what location contains.
static bool load_new_module(SourcePosition position, Program *program, Module *importer,
                            Import *import, const Location *location) {
    size_t length;
    char *source = read_source(program, location->path, &length);
    if (source == NULL) {
        free(location->path);
        free(location->package_folder);
        diagnostic_report_source(position, DIAG_IMPORT_NOT_FOUND, token_text(import->path));
        return false;
    }
    Module *module = ast_new_module(program, location->path, source, importer);
    module->length = length;
    module->is_library = location->is_library;
    module->package_folder = location->package_folder;
    import->module = module;
    return parse_module(position.diagnostics, program, module) &&
           check_libraries(position.diagnostics, module);
}

// Returns false if import->module cannot be used, or is still NULL.
static bool find_or_load(Diagnostics *diagnostics, Program *program, Module *importer,
                         Import *import) {
    diagnostics->file = importer->file; // Another import may have changed it.
    SourcePosition position = {diagnostics, import->path.line, import->path.column};
    Location location = {0};
    bool success = locate_import(position, program, importer, import, &location);
    import->module = success ? find_module(program, location.path) : NULL;
    if (success && import->module == NULL) {
        return load_new_module(position, program, importer, import, &location);
    }
    free(location.path);
    free(location.package_folder);
    if (success && import->module->is_loading) {
        diagnostic_report_source(position, DIAG_IMPORT_CYCLE, token_text(import->path));
        import->module = NULL;
        return false;
    }
    return success;
}

static bool load_import(Diagnostics *diagnostics, Program *program, Module *importer,
                        Import *import) {
    bool success = mute_after_failure(diagnostics,
                                      find_or_load(diagnostics, program, importer, import));
    if (import->module == NULL && program->editor.is_tolerant) {
        // An empty file in its place: the checker needs one.
        import->module = ast_new_module(program, format_text("%s", ""), allocate(1), importer);
    }
    return success;
}

static bool load_imports(Diagnostics *diagnostics, Program *program, Module *module) {
    bool success = true;
    for (Import *import = module->imports; import != NULL; import = import->next) {
        success = load_import(diagnostics, program, module, import) && success;
        if (!success && !program->editor.is_tolerant) {
            return false;
        }
    }
    return success;
}

// Adds at the end of the program a file that nobody imports, without analyzing its
// text. Returns NULL if it is unreadable.
static Module *add_file(Diagnostics *diagnostics, Program *program, const char *path) {
    diagnostics->file = path;
    size_t length;
    char *source = read_source(program, path, &length);
    if (source == NULL) {
        diagnostic_report_unreadable_file(diagnostics);
        return NULL;
    }
    Module *module = ast_new_module(program, strdup(path), source, NULL);
    module->length = length;
    return module;
}

static bool load_prelude(Diagnostics *diagnostics, Program *program) {
    char *path = format_text("%sprelude.azr", program->library);
    Module *module = add_file(diagnostics, program, path);
    free(path);
    if (module == NULL) {
        return false;
    }
    module->is_prelude = true;
    module->is_library = true;
    return parse_module(diagnostics, program, module);
}

bool modules_load(Diagnostics *diagnostics, Program *program, const char *library,
                  const char *main_path) {
    program->library = library;
    program->project_folder = find_project_folder(main_path);
    diagnostics->file = main_path;
    bool success = program->project_folder == NULL ||
                   mute_after_failure(diagnostics,
                                      check_project(diagnostics, program->project_folder));
    bool is_tolerant = program->editor.is_tolerant;
    if (!success && !is_tolerant) {
        return false;
    }
    // After a wrong azur.toml, an editor still wants the rest: only a missing file is fatal.
    bool has_prelude = load_prelude(diagnostics, program);
    if (!has_prelude && !(is_tolerant && program->modules != NULL)) {
        return false;
    }
    Module *module = add_file(diagnostics, program, main_path);
    return module != NULL && parse_module(diagnostics, program, module) && success;
}

bool modules_load_alone(Diagnostics *diagnostics, Program *program, const char *path) {
    Module *module = add_file(diagnostics, program, path);
    return module != NULL && parser_parse(diagnostics, module, &program->types, false);
}

bool modules_parse_text(Diagnostics *diagnostics, Program *program, const char *path,
                        const char *text, size_t length) {
    diagnostics->file = path;
    char *source = allocate(length + 1); // Filled with zeros.
    memcpy(source, text, length);
    Module *module = ast_new_module(program, strdup(path), source, NULL);
    module->length = length;
    return parser_parse(diagnostics, module, &program->types, false);
}
