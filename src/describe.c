// Role: explain a name to the user of an editor, for azur lsp.
// Receives: what the name designates.
// Produces: its declaration in Azur, and the comment that the author wrote about it.

#include "describe.h"

#include "documents.h"

#include <stdlib.h>
#include <string.h>

static const BuiltinDescription builtins[] = {
    {"print", "value: int | float | bool | string | enum | any", "", "Writes the value, then a line break."},
    {"int", "value: float", ": int", "The number without its decimals: `int(2.9)` gives `2`."},
    {"float", "value: int", ": float", "The same number, as a `float`."},
    {"string", "value: int | float | bool | enum | any", ": string", "The text that `print` would write."},
    {"error", "message: string", "",
     "Stops the program with this message, or goes back to the nearest `pcall`."},
    {"type", "value: any", ": string",
     "The type of what an `any` holds: `\"int\"`, `\"float\"`, `\"bool\"`, `\"string\"`, "
     "`\"table\"` or `\"nil\"`."},
};

const BuiltinDescription *describe_builtin(const char *name, size_t length) {
    for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]); i++) {
        if (strlen(builtins[i].name) == length &&
            memcmp(builtins[i].name, name, length) == 0) {
            return &builtins[i];
        }
    }
    return NULL;
}

// --- Declarations ---

static void add_token(Text *output, Token token) {
    text_add(output, token.start, token.length);
}

void describe_parameter(Text *output, const Parameter *parameter) {
    add_token(output, parameter->name);
    if (parameter->type != NULL) {
        text_add_format(output, ": %s", parameter->type->name);
    }
}

void describe_function(Text *output, const Function *function) {
    text_add_string(output, ast_is_extern(function) ? "extern function " : "function ");
    if (function->receiver != NULL) {
        text_add_format(output, "%s.", function->receiver->name);
    }
    add_token(output, function->name);
    text_add_string(output, "(");
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        describe_parameter(output, parameter);
        text_add_string(output, parameter->next != NULL ? ", " : "");
    }
    text_add_string(output, ")");
    if (function->return_type != NULL) {
        text_add_format(output, ": %s", function->return_type->name);
    }
}

static void add_field(Text *output, const Field *field) {
    text_add_string(output, field->is_weak ? "weak " : "");
    add_token(output, field->name);
    text_add_format(output, ": %s", field->type->name);
}

void describe_case(Text *output, const Structure *choice) {
    add_token(output, choice->name);
    for (const Field *field = choice->fields; field != NULL; field = field->next) {
        text_add_string(output, field == choice->fields ? "(" : ", ");
        add_field(output, field);
    }
    text_add_string(output, choice->fields != NULL ? ")" : "");
}

void describe_structure(Text *output, const Structure *structure) {
    text_add_string(output, structure->cases != NULL ? "enum " : "type ");
    add_token(output, structure->name);
    if (structure->alias != NULL) {
        text_add_format(output, " = %s", structure->alias->name);
        return;
    }
    text_add_string(output, " = {\n");
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        text_add_string(output, "  ");
        add_field(output, field);
        text_add_string(output, ",\n");
    }
    for (const Structure *choice = structure->cases; choice != NULL; choice = choice->next) {
        text_add_string(output, "  ");
        describe_case(output, choice);
        text_add_string(output, ",\n");
    }
    text_add_string(output, "}");
}

// --- Comments ---

static const char *line_start(const char *source, const char *place) {
    while (place > source && place[-1] != '\n') {
        place--;
    }
    return place;
}

// The start of the comment of a line that contains nothing else, or NULL.
static const char *comment_of_line(const char *line) {
    line += strspn(line, " \t");
    return line[0] == '-' && line[1] == '-' ? line + 2 : NULL;
}

// Adds what follows the -- on its line.
static void add_comment(Text *output, const char *comment) {
    comment += *comment == ' ';
    text_add(output, comment, strcspn(comment, "\r\n"));
    text_add_string(output, "\n");
}

static void add_comment_above(Text *output, const char *source, const char *declaration) {
    const char *end = line_start(source, declaration);
    const char *first = end;
    while (first > source && comment_of_line(line_start(source, first - 1)) != NULL) {
        first = line_start(source, first - 1);
    }
    while (first < end) {
        add_comment(output, comment_of_line(first));
        // Not strchr: a broken file can contain a zero.
        first = (const char *)memchr(first, '\n', (size_t)(end - first)) + 1;
    }
}

// status: int, -- 200 if all went well
static void add_comment_after(Text *output, const char *declaration, const char *end) {
    Lexer lexer = lexer_create(declaration, (size_t)(end - declaration));
    const char *after = declaration;
    int line = lexer.line;
    for (Token token = lexer_next(&lexer); token.kind != TOKEN_END_OF_FILE && token.line == line;
         token = lexer_next(&lexer)) {
        after = token.start + token.length;
    }
    const char *comment = after < end ? comment_of_line(after) : NULL;
    if (comment != NULL) {
        add_comment(output, comment);
    }
}

void describe_comment(Text *output, const Program *program, const char *declaration) {
    const Module *module = find_module_of(program, declaration);
    if (module != NULL) {
        add_comment_above(output, module->source, declaration);
    }
}

void describe_field_comment(Text *output, const Program *program, const char *declaration) {
    const Module *module = find_module_of(program, declaration);
    if (module != NULL) {
        add_comment_above(output, module->source, declaration);
        add_comment_after(output, declaration, module->source + module->length);
    }
}

// The comment at the top of a file says what it is for.
static void add_file_comment(Text *output, const Module *module) {
    const char *line = module->source;
    while (comment_of_line(line) != NULL) {
        add_comment(output, comment_of_line(line));
        line = strchr(line, '\n');
        if (line == NULL) {
            return;
        }
        line++;
    }
}

// --- Everything ---

static void add_declaration(Text *output, const Name *name) {
    const BuiltinDescription *builtin;
    switch (name->kind) {
    case NAME_VARIABLE:
        add_token(output, name->token);
        text_add_format(output, ": %s", name->type->name);
        break;
    case NAME_FUNCTION:
        describe_function(output, name->function);
        break;
    case NAME_FIELD:
        if (name->structure != NULL) {
            add_token(output, name->structure->name);
            text_add_string(output, ".");
        }
        add_field(output, name->field);
        break;
    case NAME_STRUCTURE:
        describe_structure(output, name->structure);
        break;
    case NAME_CASE:
        add_token(output, name->structure->enumeration->name);
        text_add_string(output, ".");
        describe_case(output, name->structure);
        break;
    case NAME_MODULE:
    case NAME_PATH:
        text_add_string(output, "import ");
        add_token(output, name->import->path);
        text_add_string(output, " as ");
        add_token(output, name->import->name);
        break;
    case NAME_BUILTIN:
        builtin = describe_builtin(name->token.start, name->token.length);
        if (builtin != NULL) {
            text_add_format(output, "function %s(%s)%s", builtin->name, builtin->parameter,
                            builtin->result);
        }
        break;
    }
}

void describe_name(Text *output, const Program *program, const Name *name) {
    text_add_string(output, "```azur\n");
    add_declaration(output, name);
    text_add_string(output, "\n```\n");
    if (name->kind == NAME_BUILTIN) {
        const BuiltinDescription *builtin =
            describe_builtin(name->token.start, name->token.length);
        text_add_string(output, builtin != NULL ? builtin->comment : "");
    } else if (name->kind == NAME_FIELD || name->kind == NAME_CASE) {
        describe_field_comment(output, program, name->declaration);
    } else if (name->kind == NAME_MODULE || name->kind == NAME_PATH) {
        add_file_comment(output, name->import->module);
    } else if (name->kind != NAME_VARIABLE || name->type->kind == TYPE_FUNCTION) {
        describe_comment(output, program, name->declaration);
    }
}
