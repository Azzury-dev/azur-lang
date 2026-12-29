// Role: rename a variable, a function, a field, a type or a module everywhere, for azur lsp.
// Receives: a place in a document, and the new name.
// Produces: the edits to make in each file, or the reason of a refusal. Changes no file itself.
//
// 1. Look for the files that could contain the name: those of the project.
// 2. Analyze each one, and note where it uses what is renamed.
// 3. Analyze each one again with the new name: there must be neither a new error, nor a place
//    that now designates something else.

#include "rename.h"

#include "files.h"
#include "json.h"
#include "locations.h"
#include "memory.h"
#include "packages.h"
#include "system.h"

#include <stdlib.h>
#include <string.h>

// Beyond that, the folder is probably not that of a project, but the whole disk.
#define MAX_ENTRIES 20000
#define MAX_DEPTH 30

// A place to change.
typedef struct {
    char *path; // Complete.
    size_t offset;
} Edit;

// A file to analyze as the main one: the document, or a file that may use the name.
typedef struct Root Root;
struct Root {
    char *path;
    size_t use_count; // Places that designate what is renamed, in this file and its imports.
    int error_count;
    Root *next;
};

typedef struct {
    const Documents *documents;
    Token old_name;
    const char *new_name;
    char *declared_path;     // The file that declares the name.
    size_t declared_offset;  // Where, in this file.
    Root *roots;
    Edit *edits; // Sorted by collect_edits, without doubles.
    size_t edit_count;
    size_t edit_capacity;
    int entry_count; // Files and folders seen in the project.
} Rename;

// --- What can be renamed ---

static const char *declaration_refusal(const Analysis *analysis, const Name *name) {
    const Module *declared = find_module_of(&analysis->program, name->declaration);
    if (name->kind == NAME_BUILTIN || declared == NULL) {
        return "this name belongs to Azur";
    }
    if (declared->is_library) {
        return "this name belongs to the library of Azur";
    }
    if (declared->package_folder != NULL) {
        return "this name belongs to a package";
    }
    if (name->function != NULL && ast_is_extern(name->function)) {
        return "this name is the one of the C library";
    }
    return NULL;
}

const char *rename_refusal(const Document *document, const char *place, Name *name) {
    const Analysis *analysis = document->analysis;
    if (analysis->module == NULL ||
        !names_find(&analysis->program, analysis->module, place, name) ||
        name->kind == NAME_PATH) {
        return "there is no name to change here";
    }
    if (analysis->errors.is_muted) {
        return "correct the errors of the file first: some places cannot be understood";
    }
    return declaration_refusal(analysis, name);
}

static bool is_valid_name(const char *name) {
    Lexer lexer = lexer_create(name, strlen(name));
    Token token = lexer_next(&lexer);
    return token.kind == TOKEN_IDENTIFIER && token.start == name && name[token.length] == '\0';
}

// --- Files of the project ---

static void add_root(Rename *rename, const char *path) {
    char *real = find_real_path(path);
    Root **slot = &rename->roots;
    while (*slot != NULL && strcmp((*slot)->path, real) != 0) {
        slot = &(*slot)->next;
    }
    if (*slot != NULL) {
        free(real);
        return;
    }
    *slot = allocate(sizeof(Root));
    (*slot)->path = real;
}

static bool contains(const char *text, size_t length, Token name) {
    for (size_t i = 0; i + name.length <= length; i++) {
        if (text[i] == name.start[0] && memcmp(text + i, name.start, name.length) == 0) {
            return true;
        }
    }
    return false;
}

// The other files matter only if they contain the name.
static void add_file(Rename *rename, const char *path) {
    size_t length;
    char *text = documents_read(rename->documents, NULL, path, &length);
    if (text != NULL && contains(text, length, rename->old_name)) {
        add_root(rename, path);
    }
    free(text);
}

// The packages are not changed: they come from elsewhere.
static bool is_searched_folder(const char *name) {
    return name[0] != '.' && strcmp(name, PACKAGES_FOLDER) != 0;
}

static void add_files_of(Rename *rename, const char *folder, int depth) {
    size_t count = 0;
    char **names = system_list_folder(folder, &count);
    for (size_t i = 0; names != NULL && i < count; i++) {
        char *path = format_text("%s/%s", folder, names[i]);
        size_t length = strlen(names[i]);
        rename->entry_count++;
        if (length > 4 && strcmp(names[i] + length - 4, ".azr") == 0 && system_is_file(path)) {
            add_file(rename, path);
        } else if (depth < MAX_DEPTH && rename->entry_count < MAX_ENTRIES &&
                   is_searched_folder(names[i]) && system_is_folder(path)) {
            add_files_of(rename, path, depth + 1);
        }
        free(path);
        free(names[i]);
    }
    free(names);
}

// A variable or the name given to an import is only known in its file.
static void find_roots(Rename *rename, const Document *document, const Name *name) {
    add_root(rename, document->path);
    if (name->kind == NAME_VARIABLE || name->kind == NAME_MODULE ||
        !system_is_absolute(document->path)) {
        return;
    }
    // The folder of azur.toml, or that of the file if it is not in a project.
    const char *project = document->analysis->program.project_folder;
    const char *end = strrchr(document->path, '/');
    char *folder = project != NULL ? system_real_path(project)
                                   : copy_start(document->path, (size_t)(end - document->path));
    if (folder != NULL) {
        add_files_of(rename, folder, 0);
    }
    free(folder);
}

// --- Places to change ---

typedef struct {
    const char *declaration;
    const Module *module;
    size_t *offsets; // Where module uses the name, perhaps twice the same.
    size_t count;
    size_t capacity;
} Uses;

static void note_use(const Name *name, void *context) {
    Uses *uses = context;
    if (name->declaration != uses->declaration) {
        return;
    }
    if (uses->count == uses->capacity) {
        uses->capacity = 2 * uses->capacity + 16;
        size_t *larger = allocate(uses->capacity * sizeof(size_t));
        if (uses->count > 0) {
            memcpy(larger, uses->offsets, uses->count * sizeof(size_t));
        }
        free(uses->offsets);
        uses->offsets = larger;
    }
    uses->offsets[uses->count++] = (size_t)(name->token.start - uses->module->source);
}

static int compare_offsets(const void *left, const void *right) {
    size_t a = *(const size_t *)left;
    size_t b = *(const size_t *)right;
    return (a > b) - (a < b);
}

// The places of module that designate declaration, sorted, without doubles.
static Uses find_uses(const Program *program, const Module *module, const char *declaration) {
    Uses uses = {.declaration = declaration, .module = module};
    names_visit(program, module, note_use, &uses);
    if (uses.count > 0) {
        qsort(uses.offsets, uses.count, sizeof(size_t), compare_offsets);
    }
    size_t kept = 0;
    for (size_t i = 0; i < uses.count; i++) {
        if (kept == 0 || uses.offsets[i] != uses.offsets[kept - 1]) {
            uses.offsets[kept++] = uses.offsets[i];
        }
    }
    uses.count = kept;
    return uses;
}

// Two analyses can see the same file.
static void add_edit(Rename *rename, const char *path, size_t offset) {
    for (size_t i = 0; i < rename->edit_count; i++) {
        if (rename->edits[i].offset == offset && strcmp(rename->edits[i].path, path) == 0) {
            return;
        }
    }
    if (rename->edit_count == rename->edit_capacity) {
        rename->edit_capacity = 2 * rename->edit_capacity + 16;
        Edit *larger = allocate(rename->edit_capacity * sizeof(Edit));
        if (rename->edit_count > 0) {
            memcpy(larger, rename->edits, rename->edit_count * sizeof(Edit));
        }
        free(rename->edits);
        rename->edits = larger;
    }
    rename->edits[rename->edit_count++] = (Edit){format_text("%s", path), offset};
}

static int compare_edits(const void *left, const void *right) {
    const Edit *a = left;
    const Edit *b = right;
    int order = strcmp(a->path, b->path);
    return order != 0 ? order : (a->offset > b->offset) - (a->offset < b->offset);
}

// What the file path declares at this offset, seen from another analysis. NULL if the file is
// not imported there.
static const char *find_declaration(const Analysis *analysis, const char *path, size_t offset) {
    for (const Module *module = analysis->program.modules; module != NULL;
         module = module->next) {
        char *real = module->is_library ? NULL : find_real_path(module->file);
        bool is_same = real != NULL && strcmp(real, path) == 0;
        free(real);
        if (is_same && offset < module->length) {
            return module->source + offset;
        }
    }
    return NULL;
}

// Counts the uses of what is declared at this offset. If edits is not NULL, also notes them.
static size_t count_uses(const Analysis *analysis, const char *path, size_t offset,
                         Rename *edits) {
    const char *declaration = find_declaration(analysis, path, offset);
    size_t count = 0;
    for (const Module *module = analysis->program.modules;
         declaration != NULL && module != NULL; module = module->next) {
        if (module->is_library) {
            continue;
        }
        Uses uses = find_uses(&analysis->program, module, declaration);
        char *real = find_real_path(module->file);
        for (size_t i = 0; edits != NULL && i < uses.count; i++) {
            add_edit(edits, real, uses.offsets[i]);
        }
        count += uses.count;
        free(real);
        free(uses.offsets);
    }
    return count;
}

// Returns NULL, or the reason of a refusal.
static char *collect_edits(Rename *rename) {
    for (Root *root = rename->roots; root != NULL; root = root->next) {
        Analysis *analysis = analysis_create(rename->documents, NULL, root->path, false, 0);
        bool is_understood = analysis->module != NULL && !analysis->errors.is_muted;
        root->error_count = analysis->errors.count;
        root->use_count =
            count_uses(analysis, rename->declared_path, rename->declared_offset, rename);
        analysis_free(analysis);
        if (!is_understood) {
            return format_text("correct the errors of %s first: it may use this name", root->path);
        }
    }
    if (rename->edit_count > 0) {
        qsort(rename->edits, rename->edit_count, sizeof(Edit), compare_edits);
    }
    return NULL;
}

// --- Checking the result ---

static void free_replacements(Replacement *replacement) {
    while (replacement != NULL) {
        Replacement *next = replacement->next;
        free(replacement->path);
        free(replacement->text);
        free(replacement);
        replacement = next;
    }
}

// The text of a file with its edits, from the edit first. Returns the index of the first edit
// of the next file.
static size_t replace_in_file(const Rename *rename, size_t first, Replacement *replacement) {
    const char *path = rename->edits[first].path;
    size_t length = 0;
    char *text = documents_read(rename->documents, NULL, path, &length);
    Text changed = {0};
    size_t position = 0;
    size_t i = first;
    for (; i < rename->edit_count && strcmp(rename->edits[i].path, path) == 0; i++) {
        size_t offset = rename->edits[i].offset;
        if (text == NULL || offset + rename->old_name.length > length) {
            continue; // The file has just changed on the disk.
        }
        text_add(&changed, text + position, offset - position);
        text_add_string(&changed, rename->new_name);
        position = offset + rename->old_name.length;
    }
    if (text != NULL) {
        text_add(&changed, text + position, length - position);
    }
    free(text);
    replacement->path = format_text("%s", path);
    replacement->text = changed.bytes != NULL ? changed.bytes : allocate(1);
    replacement->length = changed.length;
    return i;
}

static Replacement *create_replacements(const Rename *rename) {
    Replacement *first = NULL;
    for (size_t i = 0; i < rename->edit_count;) {
        Replacement *replacement = allocate(sizeof(Replacement));
        i = replace_in_file(rename, i, replacement);
        replacement->next = first;
        first = replacement;
    }
    return first;
}

// The edits before the declaration move it.
static size_t new_declared_offset(const Rename *rename) {
    size_t offset = rename->declared_offset;
    for (size_t i = 0; i < rename->edit_count; i++) {
        if (rename->edits[i].offset < rename->declared_offset &&
            strcmp(rename->edits[i].path, rename->declared_path) == 0) {
            offset += strlen(rename->new_name);
            offset -= rename->old_name.length;
        }
    }
    return offset;
}

static char *check_result(const Rename *rename) {
    Replacement *replacements = create_replacements(rename);
    size_t offset = new_declared_offset(rename);
    char *refusal = NULL;
    for (const Root *root = rename->roots; root != NULL && refusal == NULL; root = root->next) {
        Analysis *analysis =
            analysis_create(rename->documents, replacements, root->path, false, 0);
        size_t count = count_uses(analysis, rename->declared_path, offset, NULL);
        if (analysis->errors.count > root->error_count && analysis->errors.kept != NULL) {
            refusal = format_text("%s cannot be the new name: %s", rename->new_name,
                                  analysis->errors.kept->message);
        } else if (count != root->use_count) {
            refusal = format_text("%s already designates something else in %s",
                                  rename->new_name, root->path);
        }
        analysis_free(analysis);
    }
    free_replacements(replacements);
    return refusal;
}

// --- Answer ---

static void write_edits(Text *output, const Rename *rename) {
    text_add_string(output, "{\"changes\":{");
    for (size_t i = 0; i < rename->edit_count;) {
        const char *path = rename->edits[i].path;
        const Document *document = rename->documents->first;
        while (document != NULL && strcmp(document->path, path) != 0) {
            document = document->next;
        }
        char *uri = document != NULL ? format_text("%s", document->uri) : uri_from_path(path);
        size_t length = 0;
        char *text = documents_read(rename->documents, NULL, path, &length);
        text_add_string(output, i > 0 ? "," : "");
        json_write_string(output, uri);
        text_add_string(output, ":[");
        for (size_t first = i; i < rename->edit_count && strcmp(rename->edits[i].path, path) == 0;
             i++) {
            size_t start = rename->edits[i].offset;
            if (text == NULL || start + rename->old_name.length > length) {
                continue; // The file has just changed on the disk.
            }
            text_add_string(output, i > first ? ",{\"range\":" : "{\"range\":");
            write_range(output, text, start, start + rename->old_name.length);
            text_add_string(output, ",\"newText\":");
            json_write_string(output, rename->new_name);
            text_add_string(output, "}");
        }
        text_add_string(output, "]");
        free(text);
        free(uri);
    }
    text_add_string(output, "}}");
}

static void free_rename(Rename *rename) {
    while (rename->roots != NULL) {
        Root *next = rename->roots->next;
        free(rename->roots->path);
        free(rename->roots);
        rename->roots = next;
    }
    for (size_t i = 0; i < rename->edit_count; i++) {
        free(rename->edits[i].path);
    }
    free(rename->edits);
    free(rename->declared_path);
}

char *rename_write(Text *output, const Documents *documents, const Document *document,
                   const char *place, const char *new_name) {
    Name name;
    const char *reason = rename_refusal(document, place, &name);
    if (reason != NULL) {
        return format_text("%s", reason);
    }
    if (!is_valid_name(new_name)) {
        return format_text("%s is not a name", new_name);
    }
    const Module *declared = find_module_of(&document->analysis->program, name.declaration);
    Rename rename = {.documents = documents,
                     .old_name = name.token,
                     .new_name = new_name,
                     .declared_path = find_real_path(declared->file),
                     .declared_offset = (size_t)(name.declaration - declared->source)};
    find_roots(&rename, document, &name);
    char *refusal = rename.entry_count >= MAX_ENTRIES
                        ? format_text("too many files in this folder: add an azur.toml with "
                                      "azur init in the one of the project")
                        : collect_edits(&rename);
    if (refusal == NULL) {
        refusal = check_result(&rename);
    }
    if (refusal == NULL) {
        write_edits(output, &rename);
    }
    free_rename(&rename);
    return refusal;
}
