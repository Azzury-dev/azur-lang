// Role: azur lsp, the server that editors start to understand Azur.
// Receives: the messages of the Language Server Protocol, on the standard input.
// Produces: the answers and the errors of the open files, on the standard output.
//
// A message is a header, Content-Length: N, an empty line, then N bytes of JSON. If it has an id,
// it is a request that expects an answer. Otherwise it is a notification. Everything is done in
// order, one message after the other: an analysis takes a few milliseconds.
//
// The protocol: https://microsoft.github.io/language-server-protocol/
//
// To add a request: a function here, its line in requests, and what write_capabilities announces.

#include "lsp.h"

#include "completion.h"
#include "describe.h"
#include "documents.h"
#include "files.h"
#include "format.h"
#include "json.h"
#include "locations.h"
#include "memory.h"
#include "modules.h"
#include "names.h"
#include "rename.h"
#include "system.h"
#include "version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Numbers chosen by the protocol.
#define ERROR_PARSE (-32700)
#define ERROR_UNKNOWN_METHOD (-32601)
#define ERROR_REFUSED (-32803)

#define MAX_ID 9e15 // Beyond, a double does not hold every integer.

#define MAX_ERRORS 100 // For each file.

#define MAX_TAB_SIZE 100 // Beyond, the editor is wrong.

// Much more than any source file: a larger number is a mistake.
#define MAX_MESSAGE (256u * 1024 * 1024)

typedef struct {
    Documents documents;
    bool is_shut_down; // The editor announced that it will stop.
    bool is_finished;
} Server;

// --- Messages ---

// Reads a line of a header, in lower case: the protocol accepts both. Returns false at the end of
// the input.
static bool read_line(char *line, size_t size) {
    if (fgets(line, (int)size, stdin) == NULL) {
        return false;
    }
    line[strcspn(line, "\r\n")] = '\0';
    for (char *c = line; *c != '\0'; c++) {
        *c = *c >= 'A' && *c <= 'Z' ? (char)(*c - 'A' + 'a') : *c;
    }
    return true;
}

// Returns the content of the next message, to free, or NULL if there are no more.
static char *read_message(size_t *length) {
    char line[256];
    const char *name = "content-length:";
    *length = 0;
    do {
        if (!read_line(line, sizeof(line))) {
            return NULL;
        }
        if (strncmp(line, name, strlen(name)) == 0) {
            *length = (size_t)strtoul(line + strlen(name), NULL, 10);
        }
    } while (line[0] != '\0' || *length == 0);
    if (*length > MAX_MESSAGE) {
        return NULL;
    }
    char *content = allocate(*length + 1); // Filled with zeros.
    if (fread(content, 1, *length, stdin) != *length) {
        free(content);
        return NULL;
    }
    return content;
}

static void send(const Text *content) {
    printf("Content-Length: %zu\r\n\r\n", content->length);
    fwrite(content->bytes, 1, content->length, stdout);
    fflush(stdout);
}

static void begin_answer(Text *output, const JsonValue *id) {
    text_add_string(output, "{\"jsonrpc\":\"2.0\",\"id\":");
    if (id != NULL && id->kind == JSON_STRING) {
        json_write(output, id->text, id->length);
    } else if (id != NULL && id->kind == JSON_NUMBER && id->number >= -MAX_ID &&
               id->number <= MAX_ID) {
        text_add_format(output, "%.17g", id->number);
    } else {
        text_add_string(output, "null");
    }
}

static void send_error(const JsonValue *id, int code, const char *message) {
    Text output = {0};
    begin_answer(&output, id);
    text_add_format(&output, ",\"error\":{\"code\":%d,\"message\":", code);
    json_write_string(&output, message);
    text_add_string(&output, "}}");
    send(&output);
    free(output.bytes);
}

// --- Errors of the files ---

// Underlines from the error to the end of the token.
static void write_error_range(Text *output, const Document *document,
                              const KeptDiagnostic *error) {
    size_t start =
        offset_of_error(document->text, document->length, error->line, error->column);
    Lexer lexer = lexer_create(document->text + start, document->length - start);
    Token token = lexer_next(&lexer);
    bool is_here = token.start == document->text + start && token.line == 1;
    // An error can also be in the middle of a token, on what is not one alone.
    size_t length = is_here && lexer.line == 1 ? token.length : 0;
    write_range(output, document->text, start, start + length);
}

static bool is_main_file(const Analysis *analysis, const KeptDiagnostic *error) {
    return analysis->module != NULL && strcmp(error->file, analysis->module->file) == 0;
}

// The import that leads to an error of another file: the one of this file, otherwise the first
// one, because the file is then imported by an imported file. NULL if there is no import: the
// library of Azur is missing.
static const Import *find_guilty_import(const Analysis *analysis, const KeptDiagnostic *error) {
    if (analysis->module == NULL) {
        return NULL;
    }
    const Import *import = analysis->module->imports;
    while (import != NULL && strcmp(import->module->file, error->file) != 0) {
        import = import->next;
    }
    return import != NULL ? import : analysis->module->imports;
}

static void write_diagnostic(Text *output, const Document *document,
                             const KeptDiagnostic *error) {
    const Analysis *analysis = document->analysis;
    bool is_here = is_main_file(analysis, error);
    const Import *import = is_here ? NULL : find_guilty_import(analysis, error);
    text_add_string(output, "{\"range\":");
    if (import != NULL) {
        size_t start = (size_t)(import->path.start - analysis->module->source);
        write_range(output, document->text, start, start + import->path.length);
    } else if (is_here) {
        write_error_range(output, document, error);
    } else {
        write_range(output, document->text, 0, 0);
    }
    text_add_format(output, ",\"severity\":1,\"code\":\"%s\",\"source\":\"azur\",\"message\":",
                    error->code);
    char *message = is_here ? format_text("%s", error->message)
                            : format_text("%s:%d: %s", error->file, error->line, error->message);
    json_write_string(output, message);
    text_add_string(output, "}");
    free(message);
}

// The first ones are at the end of the list. Nobody reads thousands of errors, and sending them
// at each change would slow down the editor.
static const KeptDiagnostic *first_errors(const Diagnostics *errors) {
    int count = 0;
    for (const KeptDiagnostic *error = errors->kept; error != NULL; error = error->next) {
        count++;
    }
    const KeptDiagnostic *first = errors->kept;
    for (; count > MAX_ERRORS; count--) {
        first = first->next;
    }
    return first;
}

// document is NULL to erase those of a file that is no longer open.
static void send_diagnostics(const Server *server, const char *uri,
                             const Document *document) {
    Text output = {0};
    text_add_string(&output, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/"
                             "publishDiagnostics\",\"params\":{\"uri\":");
    json_write_string(&output, uri);
    text_add_string(&output, ",\"diagnostics\":[");
    // The files of the library use what is forbidden to the others: their errors mean nothing.
    if (document != NULL && !documents_is_library(&server->documents, document->path)) {
        const KeptDiagnostic *error = first_errors(&document->analysis->errors);
        for (; error != NULL; error = error->next) {
            write_diagnostic(&output, document, error);
            text_add_string(&output, error->next != NULL ? "," : "");
        }
    }
    text_add_string(&output, "]}}");
    send(&output);
    free(output.bytes);
}

// --- Notifications ---

static void check_again(const Server *server, Document *document) {
    documents_analyze(&server->documents, document);
    send_diagnostics(server, document->uri, document);
}

static void check_all_again(const Server *server) {
    for (Document *document = server->documents.first; document != NULL;
         document = document->next) {
        check_again(server, document);
    }
}

static void set_text(Server *server, const char *uri, const JsonValue *text) {
    if (uri == NULL || json_text(text) == NULL) {
        return;
    }
    Document *changed = documents_set(&server->documents, uri, text->text, text->length);
    send_diagnostics(server, uri, changed);
    for (Document *document = server->documents.first; document != NULL;
         document = document->next) {
        if (document != changed && documents_depend(document, changed->path)) {
            check_again(server, document);
        }
    }
}

static const char *document_uri(const JsonValue *parameters) {
    return json_text(json_get(json_get(parameters, "textDocument"), "uri"));
}

static void did_open(Server *server, const JsonValue *parameters) {
    const JsonValue *text = json_get(json_get(parameters, "textDocument"), "text");
    set_text(server, document_uri(parameters), text);
    check_all_again(server); // Another file may have looked for this one in vain.
}

// The capabilities ask for the whole text each time: the last change holds it.
static void did_change(Server *server, const JsonValue *parameters) {
    const JsonValue *changes = json_get(parameters, "contentChanges");
    const JsonValue *change = changes != NULL ? changes->first : NULL;
    while (change != NULL && change->next != NULL) {
        change = change->next;
    }
    set_text(server, document_uri(parameters), json_get(change, "text"));
}

static void did_close(Server *server, const JsonValue *parameters) {
    const char *uri = document_uri(parameters);
    Document *document = uri != NULL ? documents_find(&server->documents, uri) : NULL;
    if (document != NULL) {
        send_diagnostics(server, uri, NULL);
        documents_close(&server->documents, document);
        check_all_again(server); // Its text is now the one of the disk.
    }
}

// A file was saved, or changed outside of the editor.
static void files_changed(Server *server, const JsonValue *parameters) {
    (void)parameters;
    check_all_again(server);
}

static void stop(Server *server, const JsonValue *parameters) {
    (void)parameters;
    server->is_finished = true;
}

// --- Requests ---
// Each one writes its result in output. It can instead return the reason of a refusal, to free.

static char *initialize(Server *server, const JsonValue *parameters, Text *output) {
    (void)server;
    (void)parameters;
    text_add_string(output,
                    "{\"capabilities\":{"
                    "\"textDocumentSync\":{\"openClose\":true,\"change\":1,\"save\":true},"
                    "\"completionProvider\":{\"triggerCharacters\":[\".\",\":\",\"\\\"\",\"/\"]},"
                    "\"hoverProvider\":true,"
                    "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]},"
                    "\"definitionProvider\":true,"
                    "\"renameProvider\":{\"prepareProvider\":true},"
                    "\"documentFormattingProvider\":true,"
                    "\"documentOnTypeFormattingProvider\":{\"firstTriggerCharacter\":\"e\","
                    "\"moreTriggerCharacter\":[\"d\",\"f\",\" \"]}},"
                    "\"serverInfo\":{\"name\":\"azur\",\"version\":\"" AZUR_VERSION "\"}}");
    return NULL;
}

static char *shut_down(Server *server, const JsonValue *parameters, Text *output) {
    (void)parameters;
    server->is_shut_down = true;
    text_add_string(output, "null");
    return NULL;
}

// The document of a request, and the offset of its position. NULL if it is not open.
static const Document *find_place(const Server *server, const JsonValue *parameters,
                                  size_t *offset) {
    const char *uri = document_uri(parameters);
    const Document *document = uri != NULL ? documents_find(&server->documents, uri) : NULL;
    if (document != NULL) {
        const JsonValue *position = json_get(parameters, "position");
        *offset = offset_of(document->text, document->length,
                            (Position){json_int(json_get(position, "line")),
                                       json_int(json_get(position, "character"))});
    }
    return document;
}

static char *complete(Server *server, const JsonValue *parameters, Text *output) {
    size_t offset;
    const Document *document = find_place(server, parameters, &offset);
    if (document == NULL) {
        text_add_string(output, "null");
    } else {
        completion_write(output, &server->documents, document, offset);
    }
    return NULL;
}

static char *help_with_signature(Server *server, const JsonValue *parameters, Text *output) {
    size_t offset;
    const Document *document = find_place(server, parameters, &offset);
    if (document == NULL) {
        text_add_string(output, "null");
    } else {
        completion_write_signature(output, &server->documents, document, offset);
    }
    return NULL;
}

// The name at the position of a request. Returns NULL if there is none.
static const Document *find_name_at(const Server *server, const JsonValue *parameters,
                                    Name *name) {
    size_t offset;
    const Document *document = find_place(server, parameters, &offset);
    const Module *module = document != NULL ? document->analysis->module : NULL;
    bool is_found = module != NULL && names_find(&document->analysis->program, module,
                                                 module->source + offset, name);
    return is_found ? document : NULL;
}

static void write_token_range(Text *output, const Document *document, Token token) {
    size_t start = (size_t)(token.start - document->analysis->module->source);
    write_range(output, document->text, start, start + token.length);
}

static char *hover(Server *server, const JsonValue *parameters, Text *output) {
    Name name;
    const Document *document = find_name_at(server, parameters, &name);
    if (document == NULL) {
        text_add_string(output, "null");
        return NULL;
    }
    Text description = {0};
    describe_name(&description, &document->analysis->program, &name);
    text_add_string(output, "{\"contents\":{\"kind\":\"markdown\",\"value\":");
    json_write(output, description.bytes, description.length);
    text_add_string(output, "},\"range\":");
    write_token_range(output, document, name.token);
    text_add_string(output, "}");
    free(description.bytes);
    return NULL;
}

// module holds the declaration, from start to end.
static void write_location(Text *output, const Server *server, const Module *module,
                           size_t start, size_t end) {
    char *path = find_real_path(module->file);
    char *uri = documents_uri_of(&server->documents, path);
    text_add_string(output, "{\"uri\":");
    json_write_string(output, uri);
    text_add_string(output, ",\"range\":");
    write_range(output, module->source, start, end);
    text_add_string(output, "}");
    free(uri);
    free(path);
}

static char *go_to_definition(Server *server, const JsonValue *parameters, Text *output) {
    Name name;
    const Document *document = find_name_at(server, parameters, &name);
    bool is_import = document != NULL && name.import != NULL;
    const Module *module = is_import          ? name.import->module
                           : document != NULL ? find_module_of(&document->analysis->program,
                                                               name.declaration)
                                              : NULL;
    if (module == NULL || module->file[0] == '\0') { // Built in, or import not found.
        text_add_string(output, "null");
        return NULL;
    }
    size_t start = is_import ? 0 : (size_t)(name.declaration - module->source);
    write_location(output, server, module, start, start + (is_import ? 0 : name.token.length));
    return NULL;
}

static char *prepare_rename(Server *server, const JsonValue *parameters, Text *output) {
    size_t offset;
    const Document *document = find_place(server, parameters, &offset);
    const Module *module = document != NULL ? document->analysis->module : NULL;
    Name name;
    const char *refusal =
        module != NULL ? rename_refusal(&server->documents, document, module->source + offset, &name)
                       : "this file is not open";
    if (refusal != NULL) {
        return format_text("%s", refusal);
    }
    write_token_range(output, document, name.token);
    return NULL;
}

static char *rename_name(Server *server, const JsonValue *parameters, Text *output) {
    size_t offset;
    const Document *document = find_place(server, parameters, &offset);
    const char *new_name = json_text(json_get(parameters, "newName"));
    if (document == NULL || document->analysis->module == NULL || new_name == NULL) {
        return format_text("this file is not open");
    }
    return rename_write(output, &server->documents, document,
                        document->analysis->module->source + offset, new_name);
}

// As azur fmt: a badly written file is not changed.
static char *format_document(Server *server, const JsonValue *parameters, Text *output) {
    size_t offset;
    const Document *document = find_place(server, parameters, &offset);
    text_add_string(output, "[");
    if (document != NULL) {
        Program program = {0};
        Diagnostics diagnostics = {.is_kept = true};
        if (modules_parse_text(&diagnostics, &program, document->path, document->text,
                               document->length)) {
            Text text = format_module(ast_main_module(&program));
            if (text.length != document->length ||
                memcmp(text.bytes, document->text, text.length) != 0) {
                text_add_string(output, "{\"range\":");
                write_range(output, document->text, 0, document->length);
                text_add_string(output, ",\"newText\":");
                json_write(output, text.bytes, text.length);
                text_add_string(output, "}");
            }
            free(text.bytes);
        }
        diagnostics_free(&diagnostics);
        ast_free_program(&program);
    }
    text_add_string(output, "]");
    return NULL;
}

// The editor puts "case" and "end" too far to the right: only the program tells where a match
// starts. steps is what must be before the line, written as the editor asks.
static void write_indent(Text *output, const Document *document, size_t line_start, size_t steps,
                         const JsonValue *options) {
    size_t end = line_start;
    while (document->text[end] == ' ' || document->text[end] == '\t') {
        end++;
    }
    const JsonValue *spaces = json_get(options, "insertSpaces");
    bool uses_tabs = spaces != NULL && spaces->number == 0;
    int tab_size = json_int(json_get(options, "tabSize"));
    int width = uses_tabs ? 1 : tab_size > 0 && tab_size <= MAX_TAB_SIZE ? tab_size : 2;
    Text indent = {0};
    text_add(&indent, "", 0);
    for (size_t i = 0; i < steps * (size_t)width; i++) {
        text_add(&indent, uses_tabs ? "\t" : " ", 1);
    }
    if (indent.length != end - line_start ||
        memcmp(indent.bytes, document->text + line_start, indent.length) != 0) {
        text_add_string(output, "{\"range\":");
        write_range(output, document->text, line_start, end);
        text_add_string(output, ",\"newText\":");
        json_write(output, indent.bytes, indent.length);
        text_add_string(output, "}");
    }
    free(indent.bytes);
}

static char *indent_typed_line(Server *server, const JsonValue *parameters, Text *output) {
    size_t offset;
    size_t steps;
    const Document *document = find_place(server, parameters, &offset);
    text_add_string(output, "[");
    if (document != NULL) {
        while (offset > 0 && document->text[offset - 1] != '\n') {
            offset--;
        }
        if (format_line_indent(document->text, document->length, offset, &steps)) {
            write_indent(output, document, offset, steps, json_get(parameters, "options"));
        }
    }
    text_add_string(output, "]");
    return NULL;
}

// --- Choice of the function ---

typedef struct {
    const char *method;
    char *(*answer)(Server *server, const JsonValue *parameters, Text *output);
} Request;

static const Request requests[] = {
    {"initialize", initialize},
    {"shutdown", shut_down},
    {"textDocument/completion", complete},
    {"textDocument/hover", hover},
    {"textDocument/signatureHelp", help_with_signature},
    {"textDocument/definition", go_to_definition},
    {"textDocument/prepareRename", prepare_rename},
    {"textDocument/rename", rename_name},
    {"textDocument/formatting", format_document},
    {"textDocument/onTypeFormatting", indent_typed_line},
};

typedef struct {
    const char *method;
    void (*act)(Server *server, const JsonValue *parameters);
} Notification;

static const Notification notifications[] = {
    {"exit", stop},
    {"textDocument/didOpen", did_open},
    {"textDocument/didChange", did_change},
    {"textDocument/didClose", did_close},
    {"textDocument/didSave", files_changed},
    {"workspace/didChangeWatchedFiles", files_changed},
};

static void answer_request(Server *server, const char *method, const JsonValue *id,
                           const JsonValue *parameters) {
    for (size_t i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
        if (strcmp(requests[i].method, method) != 0) {
            continue;
        }
        Text output = {0};
        begin_answer(&output, id);
        text_add_string(&output, ",\"result\":");
        char *refusal = requests[i].answer(server, parameters, &output);
        text_add_string(&output, "}");
        if (refusal != NULL) {
            send_error(id, ERROR_REFUSED, refusal);
        } else {
            send(&output);
        }
        free(refusal);
        free(output.bytes);
        return;
    }
    send_error(id, ERROR_UNKNOWN_METHOD, "azur lsp does not know this request");
}

static void handle_message(Server *server, const JsonValue *message) {
    const char *method = json_text(json_get(message, "method"));
    const JsonValue *id = json_get(message, "id");
    const JsonValue *parameters = json_get(message, "params");
    if (method == NULL) {
        return; // An answer: the server never asks anything.
    }
    if (id != NULL) {
        answer_request(server, method, id, parameters);
        return;
    }
    for (size_t i = 0; i < sizeof(notifications) / sizeof(notifications[0]); i++) {
        if (strcmp(notifications[i].method, method) == 0) {
            notifications[i].act(server, parameters);
        }
    }
}

bool lsp_run(void) {
    Server server = {.documents = {.library = system_compiler_folder()}};
    size_t length;
    char *content;
    while (!server.is_finished && (content = read_message(&length)) != NULL) {
        JsonValue *message = json_read(content, length);
        if (message != NULL) {
            handle_message(&server, message);
        } else {
            send_error(NULL, ERROR_PARSE, "this message is not JSON");
        }
        json_free(message);
        free(content);
    }
    documents_free(&server.documents);
    return server.is_shut_down;
}
