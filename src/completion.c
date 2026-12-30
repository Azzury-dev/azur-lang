// Role: suggest what can be written at the cursor, for azur lsp.
// Receives: a document, even one that is being written: "bob.".
// Produces: the suggestions and the help on the arguments, in JSON for the editor.
//
// The compiler reads the document with a _ added at the cursor. "bob." becomes "bob._" and
// "bob:for" becomes "bob:for_": there is always a name at this place, never a keyword. The kind
// of node that has this name says what is expected there.

#include "completion.h"

#include "checker.h"
#include "cursor.h"
#include "describe.h"
#include "files.h"
#include "json.h"
#include "locations.h"
#include "memory.h"
#include "packages.h"
#include "system.h"

#include <stdlib.h>
#include <string.h>

// --- Suggestions ---

// Numbers chosen by the protocol.
typedef enum {
    ITEM_METHOD = 2,
    ITEM_FUNCTION = 3,
    ITEM_FIELD = 5,
    ITEM_VARIABLE = 6,
    ITEM_MODULE = 9,
    ITEM_ENUM = 13,
    ITEM_KEYWORD = 14,
    ITEM_FILE = 17,
    ITEM_FOLDER = 19,
    ITEM_CASE = 20,
    ITEM_STRUCT = 22,
    ITEM_TYPE = 25,
} ItemKind;

typedef struct {
    Text *output;
    const Program *program;
    const Module *module; // The file being written.
    const char *place;    // The name at the cursor, in the source of module.
    CursorPlace cursor;
    char *dot_edit; // For a method after a dot: what replaces it by a colon. Otherwise NULL.
    Token *names;   // Those already suggested: the nearest declaration comes first.
    size_t count;
    size_t capacity;
} Completion;

// Returns false if this name is already suggested.
static bool remember(Completion *completion, Token name) {
    for (size_t i = 0; i < completion->count; i++) {
        if (same_name(completion->names[i], name)) {
            return false;
        }
    }
    if (completion->count == completion->capacity) {
        completion->capacity = 2 * completion->capacity + 64;
        Token *larger = allocate(completion->capacity * sizeof(Token));
        if (completion->count > 0) {
            memcpy(larger, completion->names, completion->count * sizeof(Token));
        }
        free(completion->names);
        completion->names = larger;
    }
    completion->names[completion->count++] = name;
    return true;
}

static Token name_token(const char *name) {
    return (Token){.start = name, .length = strlen(name)};
}

// detail and comment can be empty. Both are freed here.
static void add_item(Completion *completion, Token name, ItemKind kind, Text detail,
                     Text comment) {
    if (name.length > 0 && remember(completion, name)) {
        Text *output = completion->output;
        text_add_string(output, completion->count > 1 ? ",{\"label\":" : "{\"label\":");
        json_write(output, name.start, name.length);
        text_add_format(output, ",\"kind\":%d", kind);
        if (detail.length > 0) {
            text_add_string(output, ",\"detail\":");
            json_write(output, detail.bytes, detail.length);
        }
        if (comment.length > 0) {
            text_add_string(output, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
            json_write(output, comment.bytes, comment.length);
            text_add_string(output, "}");
        }
        if (kind == ITEM_METHOD && completion->dot_edit != NULL) {
            text_add_format(output, ",\"additionalTextEdits\":[%s]", completion->dot_edit);
        }
        text_add_string(output, "}");
    }
    free(detail.bytes);
    free(comment.bytes);
}

static void add_simple(Completion *completion, const char *name, ItemKind kind) {
    add_item(completion, name_token(name), kind, (Text){0}, (Text){0});
}

static void add_function(Completion *completion, const Function *function, ItemKind kind) {
    Text detail = {0};
    Text comment = {0};
    describe_function(&detail, function);
    describe_comment(&comment, completion->program, function->name.start);
    add_item(completion, function->name, kind, detail, comment);
}

static void add_structure(Completion *completion, const Structure *structure) {
    Text detail = {0};
    Text comment = {0};
    describe_structure(&detail, structure);
    describe_comment(&comment, completion->program, structure->name.start);
    ItemKind kind = types_enum_of(structure) != NULL ? ITEM_ENUM : ITEM_STRUCT;
    add_item(completion, structure->name, kind, detail, comment);
}

// Shape, to write Shape.Circle. An alias of an enum too.
static void add_enums(Completion *completion, const Module *module, bool is_exported) {
    for (const Structure *structure = module->structures; structure != NULL;
         structure = structure->next) {
        if (types_enum_of(structure) != NULL && (structure->is_exported || !is_exported)) {
            add_structure(completion, structure);
        }
    }
}

static void add_modules(Completion *completion) {
    for (const Import *import = completion->module->imports; import != NULL;
         import = import->next) {
        Text detail = {0};
        text_add(&detail, import->path.start, import->path.length);
        add_item(completion, import->name, ITEM_MODULE, detail, (Text){0});
    }
}

// --- After a dot or a colon ---

static void add_fields(Completion *completion, const Structure *structure) {
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        Text detail = {0};
        Text comment = {0};
        text_add_string(&detail, field->type->name);
        describe_field_comment(&comment, completion->program, field->name.start);
        add_item(completion, field->name, ITEM_FIELD, detail, comment);
    }
}

static void add_cases(Completion *completion, const Structure *enumeration) {
    for (const Structure *choice = enumeration->cases; choice != NULL; choice = choice->next) {
        Text detail = {0};
        Text comment = {0};
        describe_case(&detail, choice);
        describe_field_comment(&comment, completion->program, choice->name.start);
        add_item(completion, choice->name, ITEM_CASE, detail, comment);
    }
}

// is_own chooses between the methods of the file being written and the others. The first ones
// hide the others.
static void add_methods_in(Completion *completion, const Type *type, bool is_own,
                           bool is_generic) {
    const Function *method = NULL;
    while ((method = checker_next_visible(completion->program, completion->module, method,
                                          is_generic)) != NULL) {
        if (method->receiver != NULL && (method->module == completion->module) == is_own &&
            checker_accepts_receiver(method, type)) {
            add_function(completion, method, ITEM_METHOD);
        }
    }
}

static void add_methods(Completion *completion, const Type *type) {
    add_methods_in(completion, type, true, false);
    add_methods_in(completion, type, false, false);
    add_methods_in(completion, type, false, true);
}

// Behind a T?, what T has: the error that follows explains how to test nil first.
static const Type *without_optional(const Type *type) {
    return type->kind == TYPE_OPTIONAL ? type->element : type;
}

static void add_members(Completion *completion, const Type *type) {
    if (type == NULL) { // The checker did not go there.
        return;
    }
    type = without_optional(type);
    if (type->kind == TYPE_STRUCT && completion->cursor.previous.kind == TOKEN_DOT) {
        add_fields(completion, type->structure);
    }
    if (type->kind != TYPE_UNKNOWN) {
        add_methods(completion, type);
    }
}

// After player. where player is an imported file.
static void add_exports(Completion *completion, Token alias, bool wants_types) {
    const Import *import = completion->module->imports;
    while (import != NULL && !same_name(import->name, alias)) {
        import = import->next;
    }
    if (import == NULL) {
        return;
    }
    for (const Structure *structure = import->module->structures;
         wants_types && structure != NULL; structure = structure->next) {
        if (structure->is_exported) {
            add_structure(completion, structure);
        }
    }
    if (!wants_types) {
        add_enums(completion, import->module, true);
    }
    for (const Function *function = import->module->functions;
         !wants_types && function != NULL; function = function->next) {
        if (function->is_exported && function->receiver == NULL) {
            add_function(completion, function, ITEM_FUNCTION);
        }
    }
}

// --- Names alone ---

static void add_variables(Completion *completion) {
    for (const Variable *variable = completion->program->editor.visible; variable != NULL;
         variable = variable->previous) {
        Text detail = {0};
        text_add_string(&detail, variable->type->name);
        add_item(completion, variable->name, ITEM_VARIABLE, detail, (Text){0});
    }
}

static void add_functions_in(Completion *completion, bool is_own) {
    const Function *function = NULL;
    while ((function = checker_next_visible(completion->program, completion->module, function,
                                            false)) != NULL) {
        if (function->receiver == NULL && (function->module == completion->module) == is_own) {
            add_function(completion, function, ITEM_FUNCTION);
        }
    }
}

static void add_builtins(Completion *completion) {
    const char *name;
    for (size_t i = 0; (name = checker_builtin_name(i)) != NULL; i++) {
        const BuiltinDescription *builtin = describe_builtin(name, strlen(name));
        Text detail = {0};
        Text comment = {0};
        if (builtin != NULL) {
            text_add_format(&detail, "function %s(%s)%s", name, builtin->parameter,
                            builtin->result);
            text_add_string(&comment, builtin->comment);
        }
        add_item(completion, name_token(name), ITEM_FUNCTION, detail, comment);
    }
}

// The keywords follow each other in TokenKind. The reserved ones come after them.
static void add_keywords(Completion *completion) {
    for (TokenKind kind = TOKEN_AND; kind <= TOKEN_WHILE; kind++) {
        add_simple(completion, token_kind_name(kind), ITEM_KEYWORD);
    }
    add_simple(completion, "case", ITEM_KEYWORD); // Only a keyword inside a match.
}

static void add_values(Completion *completion) {
    add_variables(completion);
    add_functions_in(completion, true);
    add_enums(completion, completion->module, false);
    add_modules(completion);
    add_functions_in(completion, false);
    add_builtins(completion);
    add_keywords(completion);
    if (completion->cursor.previous.kind == TOKEN_IN) {
        add_simple(completion, "pairs", ITEM_FUNCTION);
        add_simple(completion, "ipairs", ITEM_FUNCTION);
    }
}

static void add_types(Completion *completion) {
    for (const Structure *structure = completion->module->structures; structure != NULL;
         structure = structure->next) {
        add_structure(completion, structure);
    }
    const char *name;
    for (size_t i = 0; (name = checker_type_name(i)) != NULL; i++) {
        if (completion->cursor.is_in_extern || strncmp(name, "c_", 2) != 0) {
            add_simple(completion, name, ITEM_TYPE);
        }
    }
    add_modules(completion);
}

// Outside of any function.
static void add_declarations(Completion *completion) {
    const TokenKind keywords[] = {TOKEN_FUNCTION, TOKEN_EXPORT, TOKEN_TYPE,  TOKEN_ENUM,
                                  TOKEN_LOCAL,    TOKEN_IMPORT, TOKEN_EXTERN};
    for (size_t i = 0; i < sizeof(keywords) / sizeof(keywords[0]); i++) {
        add_simple(completion, token_kind_name(keywords[i]), ITEM_KEYWORD);
    }
}

// --- Finding what is expected ---

// The nodes that have the name at the cursor.
typedef struct {
    const char *place;
    const Expression *expression; // Or NULL.
    const Expression *table;      // The one where the name can be that of a field, or NULL.
} Target;

static void look_for_target(const Expression *expression, void *context) {
    Target *target = context;
    if (expression->token.start == target->place && target->expression == NULL) {
        target->expression = expression;
    }
    if (expression->kind != EXPRESSION_TABLE) {
        return;
    }
    for (const Expression *entry = expression->arguments; entry != NULL; entry = entry->next) {
        bool is_name_alone = entry->entry_name.length == 0 && entry->entry_key == NULL &&
                             entry->kind == EXPRESSION_VARIABLE &&
                             entry->token.start == target->place;
        if (is_name_alone || (entry->entry_name.length > 0 &&
                              entry->entry_name.start == target->place)) {
            target->table = expression;
        }
    }
}

// The type written at the cursor, or NULL.
static const Type *find_type(const Completion *completion) {
    const Type *type = completion->program->types.first;
    while (type != NULL && (type->token.start != completion->place || type->element != NULL)) {
        type = type->next;
    }
    return type;
}

static void add_after_expression(Completion *completion, const Expression *expression) {
    const Structure *named = expression->left != NULL ? expression->left->structure : NULL;
    if (expression->kind == EXPRESSION_CASE) { // After the "case" of a match.
        if (expression->type->kind == TYPE_ENUM) {
            add_cases(completion, expression->type->structure);
        }
    } else if (expression->kind == EXPRESSION_FIELD && named != NULL) { // Shape.
        add_cases(completion, types_enum_of(named));
    } else if (expression->kind == EXPRESSION_FIELD) {
        add_members(completion, expression->left->type);
    } else if (expression->kind == EXPRESSION_METHOD_CALL) {
        add_members(completion, expression->arguments->type);
    } else if (expression->module.length > 0) {
        add_exports(completion, expression->module, false);
    } else {
        add_values(completion);
    }
}

static void add_expected(Completion *completion) {
    Target target = {.place = completion->place};
    expressions_visit(completion->module, look_for_target, &target);
    const Type *type = find_type(completion);

    const Type *table = target.table != NULL ? target.table->type : NULL;
    if (table != NULL && table->kind == TYPE_STRUCT) {
        add_fields(completion, table->structure);
    }
    if (target.table != NULL && target.expression == NULL) {
        return; // name = value: only a field can be there.
    }
    if (target.expression != NULL) {
        add_after_expression(completion, target.expression);
    } else if (type != NULL && type->module.length > 0) {
        add_exports(completion, type->module, true);
    } else if (type != NULL) {
        add_types(completion);
    } else if (completion->cursor.is_first_of_line ||
               completion->cursor.previous.kind == TOKEN_EXPORT) {
        add_declarations(completion);
    }
}

// --- Paths of import ---

// Adds the files .azr and the folders of folder. The .azr of a file is not written.
static void add_folder(Completion *completion, const char *folder) {
    size_t count = 0;
    char **names = system_list_folder(folder, &count);
    for (size_t i = 0; names != NULL && i < count; i++) {
        char *path = format_text("%s/%s", folder, names[i]);
        size_t length = strlen(names[i]);
        bool is_source = length > 4 && strcmp(names[i] + length - 4, ".azr") == 0;
        bool is_folder = !is_source && names[i][0] != '.' && system_is_folder(path);
        if (is_source || is_folder) {
            Token name = {.start = names[i], .length = is_source ? length - 4 : length};
            add_item(completion, name, is_source ? ITEM_FILE : ITEM_FOLDER, (Text){0},
                     (Text){0});
        }
        free(path);
    }
    // The names were only borrowed by completion->names.
    completion->count = 0;
    for (size_t i = 0; names != NULL && i < count; i++) {
        free(names[i]);
    }
    free(names);
}

// Is it a path that an import would refuse, or that is dangerous to open?
static bool is_refused_path(const char *typed, const char *project) {
    bool is_library = strncmp(typed, "std/", 4) == 0;
    bool is_package = strncmp(typed, "pkg/", 4) == 0;
    return !system_is_harmless(typed) || (is_package && project == NULL) ||
           ((is_library || is_package) && strstr(typed, "..") != NULL);
}

// typed: what is already written between the quotes.
static void add_paths(Completion *completion, const Document *document, const char *typed) {
    const char *slash = strrchr(typed, '/');
    int length = slash != NULL ? (int)(slash - typed) : 0;
    const char *project = document->analysis->program.project_folder;
    if (is_refused_path(typed, project)) {
        return;
    }
    char *folder;
    if (strncmp(typed, "std/", 4) == 0) {
        folder = format_text("%s%.*s", completion->program->library, length, typed);
    } else if (strncmp(typed, "pkg/", 4) == 0) {
        folder = format_text("%s%s%.*s", project, PACKAGES_FOLDER,
                             length - 3, typed + 3);
    } else {
        const char *end = strrchr(document->path, '/');
        folder = format_text("%.*s%.*s", end != NULL ? (int)(end - document->path) + 1 : 0,
                             document->path, length, typed);
        if (slash == NULL) {
            add_simple(completion, "std", ITEM_FOLDER);
            add_simple(completion, "pkg", ITEM_FOLDER);
        }
    }
    if (folder[0] != '\0') { // Empty for a text that is not in a file.
        add_folder(completion, folder);
    }
    free(folder);
}

// --- Answers ---

// The document with a _ added at the cursor, checked.
static Analysis *analyze_with_name(const Documents *documents, const Document *document,
                                   size_t offset, const CursorPlace *place) {
    Text text = {0};
    text_add(&text, document->text, offset);
    text_add_string(&text, "_");
    text_add(&text, document->text + offset, document->length - offset);
    Replacement replacement = {document->path, text.bytes, text.length, NULL};
    Analysis *analysis = analysis_create(documents, &replacement, document->path, true,
                                         (size_t)(place->word - document->text));
    free(text.bytes);
    return analysis;
}

// Replaces the dot just before the cursor by a colon, to call a method. NULL if it is a colon.
static char *create_dot_edit(const Document *document, const CursorPlace *place) {
    if (place->previous.kind != TOKEN_DOT) {
        return NULL;
    }
    size_t dot = (size_t)(place->previous.start - document->text);
    Text edit = {0};
    text_add_string(&edit, "{\"range\":");
    write_range(&edit, document->text, dot, dot + 1);
    text_add_string(&edit, ",\"newText\":\":\"}");
    return edit.bytes;
}

// The author is choosing a new name: suggesting the existing ones would only disturb them.
static bool is_new_name(const CursorPlace *place) {
    TokenKind previous = place->previous.kind;
    return !place->is_first_of_line &&
           (previous == TOKEN_LOCAL || previous == TOKEN_FUNCTION || previous == TOKEN_AS ||
            previous == TOKEN_FOR || previous == TOKEN_ENUM);
}

static void complete_name(Completion *completion, const Documents *documents,
                          const Document *document, size_t offset) {
    const CursorPlace *place = &completion->cursor;
    Analysis *analysis = analyze_with_name(documents, document, offset, place);
    if (analysis->module != NULL) {
        completion->program = &analysis->program;
        completion->module = analysis->module;
        completion->place = analysis->module->source + (place->word - document->text);
        completion->dot_edit = create_dot_edit(document, place);
        add_expected(completion);
        free(completion->dot_edit);
    }
    analysis_free(analysis);
}

void completion_write(Text *output, const Documents *documents, const Document *document,
                      size_t offset) {
    Completion completion = {.output = output, .program = &document->analysis->program};
    completion.cursor = cursor_look(document->text, document->length, offset);
    const CursorPlace *place = &completion.cursor;
    text_add_string(output, "[");
    if (place->string.length > 0 && place->previous.kind == TOKEN_IMPORT) {
        const char *start = place->string.start + 1;
        char *typed = copy_start(start, (size_t)(document->text + offset - start));
        add_paths(&completion, document, typed);
        free(typed);
    } else if (!place->is_outside && !is_new_name(place)) {
        complete_name(&completion, documents, document, offset);
    }
    text_add_string(output, "]");
    free(completion.names);
}

// --- Help on the arguments ---

// A signature being written. The editor highlights one of its parameters, given by where it
// starts and ends in the label.
typedef struct {
    Text label;
    Text parameters;
} Signature;

static void add_separator(Signature *signature) {
    if (signature->parameters.length > 0) {
        text_add_string(&signature->label, ", ");
        text_add_string(&signature->parameters, ",");
    }
}

// To call once the parameter is written in the label, from start.
static void add_range(Signature *signature, size_t start) {
    text_add_format(&signature->parameters, "{\"label\":[%zu,%zu]}", start,
                    signature->label.length);
}

static void add_known_function(Signature *signature, const Function *function) {
    const Parameter *parameter = function->parameters;
    if (function->receiver != NULL && parameter != NULL) {
        parameter = parameter->next; // self is written before the colon.
    }
    text_add(&signature->label, function->name.start, function->name.length);
    text_add_string(&signature->label, "(");
    for (; parameter != NULL; parameter = parameter->next) {
        add_separator(signature);
        size_t start = signature->label.length;
        describe_parameter(&signature->label, parameter);
        add_range(signature, start);
    }
    text_add_string(&signature->label, ")");
    if (function->return_type != NULL) {
        text_add_format(&signature->label, ": %s", function->return_type->name);
    }
}

// A function held by a variable or a field: only its type is known.
static void add_function_type(Signature *signature, Token name, const Type *type) {
    text_add(&signature->label, name.start, name.length);
    text_add_string(&signature->label, "(");
    for (size_t i = 0; i < type->parameter_count; i++) {
        add_separator(signature);
        size_t start = signature->label.length;
        text_add_string(&signature->label, type->parameters[i]->name);
        add_range(signature, start);
    }
    text_add_string(&signature->label, ")");
    if (type->element != NULL) {
        text_add_format(&signature->label, ": %s", type->element->name);
    }
}

static void add_case_values(Signature *signature, const Structure *choice) {
    text_add(&signature->label, choice->name.start, choice->name.length);
    text_add_string(&signature->label, "(");
    for (const Field *field = choice->fields; field != NULL; field = field->next) {
        add_separator(signature);
        size_t start = signature->label.length;
        text_add(&signature->label, field->name.start, field->name.length);
        text_add_format(&signature->label, ": %s", field->type->name);
        add_range(signature, start);
    }
    text_add_string(&signature->label, ")");
}

static void add_called(Signature *signature, const Expression *call) {
    const Type *type = call->left != NULL ? call->left->type : NULL;
    const BuiltinDescription *builtin =
        call->builtin != BUILTIN_NONE ? describe_builtin(call->token.start, call->token.length)
                                      : NULL;
    if (call->structure != NULL) {
        add_case_values(signature, call->structure);
    } else if (call->function != NULL) {
        add_known_function(signature, call->function);
    } else if (type != NULL && type->kind == TYPE_FUNCTION) {
        add_function_type(signature, call->token, type);
    } else if (builtin != NULL) {
        text_add_format(&signature->label, "%s(", builtin->name);
        size_t start = signature->label.length;
        text_add_string(&signature->label, builtin->parameter);
        add_range(signature, start);
        text_add_format(&signature->label, ")%s", builtin->result);
    }
}

typedef struct {
    const char *place;
    const Expression *call;
} CallSearch;

static void look_for_call(const Expression *expression, void *context) {
    CallSearch *search = context;
    bool is_call = expression->kind == EXPRESSION_CALL ||
                   expression->kind == EXPRESSION_METHOD_CALL ||
                   expression->kind == EXPRESSION_CASE;
    if (is_call &&
        expression->token.start == search->place) {
        search->call = expression;
    }
}

static void write_signature(Text *output, const Analysis *analysis, const char *called,
                            int argument) {
    CallSearch search = {.place = called};
    expressions_visit(analysis->module, look_for_call, &search);
    Signature signature = {0};
    Text comment = {0};
    if (search.call != NULL) {
        add_called(&signature, search.call);
        if (search.call->function != NULL) {
            describe_comment(&comment, &analysis->program, search.call->function->name.start);
        }
    }
    if (signature.label.length == 0) {
        text_add_string(output, "null");
    } else {
        text_add_string(output, "{\"signatures\":[{\"label\":");
        json_write(output, signature.label.bytes, signature.label.length);
        if (comment.length > 0) {
            text_add_string(output, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
            json_write(output, comment.bytes, comment.length);
            text_add_string(output, "}");
        }
        text_add_format(output, ",\"parameters\":[%s]}],\"activeSignature\":0",
                        signature.parameters.length > 0 ? signature.parameters.bytes : "");
        text_add_format(output, ",\"activeParameter\":%d}", argument);
    }
    free(signature.label.bytes);
    free(signature.parameters.bytes);
    free(comment.bytes);
}

void completion_write_signature(Text *output, const Documents *documents,
                                const Document *document, size_t offset) {
    CursorPlace place = cursor_look(document->text, document->length, offset);
    if (place.called.length == 0) {
        text_add_string(output, "null");
        return;
    }
    // Inside a string, adding a _ changes nothing: the call can be read anyway.
    Analysis *analysis = analyze_with_name(documents, document, offset, &place);
    if (analysis->module != NULL) {
        const char *called =
            analysis->module->source + (place.called.start - document->text);
        write_signature(output, analysis, called, place.argument);
    } else {
        text_add_string(output, "null");
    }
    analysis_free(analysis);
}
