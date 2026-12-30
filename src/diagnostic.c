// Role: hold all the error messages of the compiler.
// Receives: the kind of error, its position and the text concerned.
// Produces: a message on stderr, or JSON on stdout.
//
// Each message is first written in memory, between start_report and
// finish_report. The diagnostic_report_... functions therefore do not need to know
// whether it will come out as text or as JSON.

#include "diagnostic.h"

#include "ast.h"
#include "files.h"
#include "memory.h"
#include "system.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *code;
    const char *message;
} DiagnosticText;

// A published code never changes meaning: tools may rely on it.
// E000x: lexer. E001x: parser. E01xx: checker.
// E02xx: runtime errors, in runtime.c. E09xx: command and system.
static const DiagnosticText diagnostic_texts[] = {
    [DIAG_UNEXPECTED_CHARACTER] = {"E0001", "unexpected character"},
    [DIAG_INTEGER_TOO_LARGE] = {"E0002", "integer too large (maximum 9223372036854775807)"},
    [DIAG_MALFORMED_NUMBER] = {"E0003", "malformed number"},
    // E0004 was used during v0: do not reuse it.
    [DIAG_FLOAT_TOO_LARGE] = {"E0005", "number too large for a float"},
    [DIAG_UNTERMINATED_STRING] = {"E0006", "string not closed before the end of the line"},
    [DIAG_UNKNOWN_ESCAPE] = {"E0007", "unknown escape (allowed: \\n \\t \\r \\\" \\\\ \\` \\{)"},
    [DIAG_INVALID_CHARACTER] = {"E0008", "invalid character in a string (UTF-8 expected)"},
    [DIAG_UNTERMINATED_TEXT] = {"E0009", "text not closed before the end of the line, or with another `text` in a value"},
    // Those of the parser are followed by "before ...": see finish_syntax_report.
    [DIAG_EXPECTED_SYMBOL] = {"E0010", ""}, // See diagnostic_report_missing_symbol.
    [DIAG_EXPECTED_NAME] = {"E0011", "expected a name"},
    [DIAG_EXPECTED_TYPE] = {"E0012", "expected a type"},
    [DIAG_EXPECTED_EXPRESSION] = {"E0013", "expected an expression"},
    [DIAG_EXPECTED_STATEMENT] = {"E0014", "expected a statement"},
    [DIAG_EXPECTED_ASSIGN_OR_CALL] = {"E0015", "expected '=' or '('"},
    [DIAG_RETURN_NOT_LAST] = {"E0016", "expected the end of the block after 'return'"},
    [DIAG_MISSING_END] = {"E0017", "expected 'end' to close"},
    [DIAG_EXPECTED_DECLARATION] = {"E0018", "expected 'export', 'function', 'type', 'enum', 'local' or 'extern'"},
    [DIAG_TOO_DEEP] = {"E0019", "code nested too deeply or expression too long, split it"},
    [DIAG_BREAK_NOT_LAST] = {"E0020", "expected the end of the block after 'break'"},
    [DIAG_CALL_WITH_DOT] = {"E0021", "a method is called with ':' and not '.', and there is no function in this field"},
    [DIAG_EXPECTED_LIBRARY] = {"E0022", "expected a library name in quotes"},
    [DIAG_LUA_FUNCTION] = {"E0023", "this Lua function does not exist in Azur"},
    [DIAG_WRONG_ARRAY_TYPE] = {"E0024", "an array is written {T}, a dictionary {[string]: T}: malformed type"},
    [DIAG_PARAMETER_WITHOUT_TYPE] = {"E0025", "every parameter has a type (name: type): expected ':'"},
    [DIAG_FOR_IN] = {"E0026", "write for i = first, last do, or for key, value in pairs(d) do, or for i, value in ipairs(t) do: expected '=' or 'in'"},
    // E0027 was used before v0.5: do not reuse it.
    [DIAG_PCALL_IN_EXPRESSION] = {"E0028", "pcall is only written local ok, result, message = pcall(f, x): expected an expression"},
    [DIAG_SEVERAL_VARIABLES] = {"E0029", "a local declares a single variable, except with pcall (3 at most): expected 'pcall'"},
    [DIAG_PCALL_ARGUMENTS] = {"E0030", "pcall takes a function then its arguments, pcall(f, x) and not pcall(f(x)): expected ',' or ')'"},
    [DIAG_MISPLACED_CONTRACT] = {"E0031", "requires and ensures go right after the signature: expected a statement"},
    [DIAG_IMPORT_NOT_FIRST] = {"E0032", "imports go at the top of the file: expected a declaration"},
    [DIAG_WRONG_EXPORT] = {"E0033", "export applies to function, type, enum or extern: expected a declaration"},
    [DIAG_EXPECTED_PATH] = {"E0034", "expected a path in quotes, like import \"player\" as player,"},
    [DIAG_EMPTY_VALUE] = {"E0035", "expected a value between { and }, or \\{ for a simple brace,"},
    [DIAG_CONTINUE_NOT_LAST] = {"E0036", "expected the end of the block after 'continue'"},
    [DIAG_RESERVED_WORD] = {"E0037", "word reserved for a future version of Azur, it cannot be used yet"},
    [DIAG_EXPECTED_CASE] = {"E0038", "a match contains cases, like case Circle(r) then: expected 'case'"},
    [DIAG_QUALIFIED_CASE] = {"E0039", "after case, write only the name of the case, Circle and not Shape.Circle: expected 'then' or '('"},
    [DIAG_UNKNOWN_VARIABLE] = {"E0101", "unknown variable"},
    [DIAG_UNKNOWN_FUNCTION] = {"E0102", "unknown function"},
    [DIAG_UNKNOWN_TYPE] = {"E0103", "unknown type"},
    [DIAG_DUPLICATE_VARIABLE] = {"E0104", "variable already declared in this block"},
    [DIAG_DUPLICATE_FUNCTION] = {"E0105", "function already defined"},
    [DIAG_REDEFINED_BUILTIN] = {"E0106", "name reserved by Azur, not allowed for a module"},
    [DIAG_MISSING_MAIN] = {"E0107", "missing required function"},
    [DIAG_WRONG_MAIN] = {"E0108", "this function must have no parameter and no return type"},
    // Followed by the subject and both types: see diagnostic_report_type.
    [DIAG_WRONG_OPERAND] = {"E0109", "wrong type for operator"},
    [DIAG_WRONG_CONDITION] = {"E0110", "wrong type for the condition of"},
    [DIAG_WRONG_VALUE] = {"E0111", "wrong type for variable"},
    [DIAG_WRONG_ARGUMENT] = {"E0112", "wrong type for an argument of"},
    [DIAG_WRONG_RETURN] = {"E0113", "wrong type for the value returned by"},
    [DIAG_ARGUMENT_COUNT] = {"E0114", "wrong number of arguments for"},
    [DIAG_NO_RESULT] = {"E0115", "this function returns nothing, its result cannot be used"},
    [DIAG_UNEXPECTED_RETURN_VALUE] = {"E0116", "value returned by a function without a return type"},
    [DIAG_MISSING_RETURN_VALUE] = {"E0117", "'return' without a value in a function that must return one"},
    [DIAG_MISSING_RETURN] = {"E0118", "missing 'return' on at least one path of the function"},
    [DIAG_MISPLACED_NOT] = {"E0119", "'not' only applies to"},
    [DIAG_NAME_OF_FUNCTION] = {"E0120", "this name is already a function"},
    [DIAG_BREAK_OUTSIDE_LOOP] = {"E0121", "'break' outside of a loop"},
    [DIAG_COUNTER_ASSIGNED] = {"E0122", "the variable of a for cannot be changed"},
    [DIAG_WRONG_BOUND] = {"E0123", "wrong type for a bound or the step of"},
    [DIAG_DUPLICATE_TYPE] = {"E0124", "type already defined"},
    [DIAG_REDEFINED_TYPE] = {"E0125", "type provided by Azur, cannot be redefined"},
    [DIAG_DUPLICATE_FIELD] = {"E0126", "field already written in this table"},
    [DIAG_UNKNOWN_FIELD] = {"E0127", "unknown field"},
    [DIAG_MISSING_FIELD] = {"E0128", "missing value for field"},
    [DIAG_UNNAMED_FIELD] = {"E0129", "expected a field name (field = value) in a table of type"},
    [DIAG_TABLE_WITHOUT_TYPE] = {"E0130", "this table needs a type (local t: Name = {...}, local t: {int} = {} or local t: {[string]: int} = {})"},
    [DIAG_UNEXPECTED_TABLE] = {"E0131", "table given instead of a value of type"},
    [DIAG_WRONG_FIELD_VALUE] = {"E0132", "wrong type for field"},
    [DIAG_WRONG_FIELD_OWNER] = {"E0133", "value without fields, cannot look up"},
    [DIAG_DOUBLE_OPTIONAL] = {"E0134", "only one '?' is allowed in"},
    [DIAG_NIL_WITHOUT_TYPE] = {"E0135", "type needed (local x: T? = nil) for variable"},
    [DIAG_ARRAY_OF_OPTIONAL] = {"E0136", "an array cannot contain nil"},
    [DIAG_NAMED_ELEMENT] = {"E0137", "an array has no fields, only values"},
    [DIAG_WRONG_ELEMENT] = {"E0138", "wrong type for a value of"},
    [DIAG_WRONG_INDEXED] = {"E0139", "this value has no elements to read with"},
    [DIAG_WRONG_INDEX] = {"E0140", "wrong type for the index after"},
    [DIAG_WRONG_SELF] = {"E0141", "the first parameter of a method must be self, of the type written before the dot"},
    [DIAG_METHOD_IS_FIELD] = {"E0142", "this type already has a field with this name"},
    [DIAG_UNKNOWN_METHOD] = {"E0143", "unknown method for this type"},
    [DIAG_WRONG_RECEIVER] = {"E0144", "wrong type to call method"},
    [DIAG_C_TYPE_OUTSIDE] = {"E0145", "type reserved for extern functions"},
    [DIAG_NOT_A_C_TYPE] = {"E0146", "type not allowed in an extern function (allowed: c_int c_string c_pointer int float bool, and functions of these types)"},
    [DIAG_WRONG_LIBRARY] = {"E0147", "invalid library name (letters, digits, _ - . +)"},
    [DIAG_OPTIONAL_RECEIVER] = {"E0148", "cannot add a method to a type with '?'"},
    [DIAG_RESERVED_EXTERN] = {"E0149", "name reserved by Azur, not allowed for an extern function"},
    [DIAG_CALL_IN_GLOBAL] = {"E0150", "a local at the top of a file can neither call a function of this file nor give one to a call"},
    [DIAG_PROVIDED_METHOD] = {"E0151", "this type already has this method, provided by an imported module"},
    [DIAG_GLOBAL_TOO_EARLY] = {"E0152", "this file local has no value yet here, declare it higher up"},
    [DIAG_PCALL_FUNCTION] = {"E0153", "pcall needs a function written in Azur"},
    [DIAG_PCALL_NO_RESULT] = {"E0154", "this function returns nothing, write local ok, message = pcall(...)"},
    [DIAG_PCALL_OUTSIDE] = {"E0155", "pcall is only possible inside a function"},
    [DIAG_IMPORT_NOT_FOUND] = {"E0156", "module not found (path without .azr, from the folder of this file)"},
    [DIAG_IMPORT_CYCLE] = {"E0157", "two modules cannot import each other, even through a third one"},
    [DIAG_DUPLICATE_IMPORT] = {"E0158", "another module already has this name"},
    [DIAG_NAME_OF_MODULE] = {"E0159", "this name is already an imported module"},
    [DIAG_PRIVATE] = {"E0160", "private to its file, declare it with export"},
    [DIAG_UNKNOWN_IN_MODULE] = {"E0161", "not in this module"},
    [DIAG_METHOD_CONFLICT] = {"E0162", "two imported modules add the same method to the same type"},
    [DIAG_DIFFERENT_EXTERN] = {"E0163", "another file declares this C function with other types"},
    [DIAG_WRONG_KEY_TYPE] = {"E0164", "a dictionary key is a string or an int"},
    [DIAG_DICTIONARY_OF_OPTIONAL] = {"E0165", "a dictionary cannot contain nil: a missing key already gives nil"},
    [DIAG_WRONG_KEY] = {"E0166", "wrong type for a key of"},
    [DIAG_ENTRY_WITHOUT_KEY] = {"E0167", "missing key, write [key] = value or name = value in"},
    [DIAG_WRONG_PAIRS] = {"E0168", "wrong type for"},
    [DIAG_WRONG_WEAK] = {"E0169", "weak needs a struct that can become nil, like weak parent: Node?, for field"},
    [DIAG_UNKNOWN_ANY] = {"E0170", "what type is this any? Store it first in a typed variable, like local n: int = x"},
    [DIAG_OPTIONAL_ANY] = {"E0171", "an any can already be nil, write any without ?"},
    [DIAG_DICTIONARY_FIELD] = {"E0172", "a dictionary is read with brackets, write d[\"name\"] and not d.name"},
    [DIAG_WRONG_TEXT_VALUE] = {"E0173", "wrong type for a value of the text"},
    [DIAG_CONTINUE_OUTSIDE_LOOP] = {"E0174", "'continue' outside of a loop"},
    [DIAG_NOT_A_FUNCTION] = {"E0175", "this value cannot be called"},
    [DIAG_FUNCTION_VALUE] = {"E0176", "only a function written in Azur is a value, write function(x: T) ... end around"},
    [DIAG_UNKNOWN_PARAMETER_TYPE] = {"E0177", "the type of this parameter cannot be guessed here, write it (name: type)"},
    [DIAG_FUNCTION_ASSIGNED] = {"E0178", "a local function cannot be replaced, declare it with local f = function(...)"},
    [DIAG_PACKAGE_NOT_INSTALLED] = {"E0179", "package not installed, run azur install, or azur add if it is new"},
    [DIAG_PACKAGE_MODIFIED] = {"E0180", "the files of this package were modified, delete its folder in pkg/ then run azur install"},
    [DIAG_IMPORT_OUTSIDE] = {"E0181", "a package can only import its own files, std/ and pkg/"},
    [DIAG_LIBRARY_NOT_DECLARED] = {"E0182", "this package uses a C library that is not in the c_libraries of its azur.toml"},
    [DIAG_CALLBACK_CAPTURES] = {"E0183", "C can only receive a function of the file, or an anonymous function that uses no local"},
    [DIAG_BOOL_DEFAULT] = {"E0184", "'or' gives no default value to a bool?, false would also be replaced: test it with ~= nil"},
    [DIAG_MODULE_VALUE] = {"E0185", "a module is not a value, use one of its functions or types: name.something"},
    [DIAG_NIL_RESULT] = {"E0186", "the type of the result cannot be guessed from nil, write it after the parameters, like (n: int): string?"},
    [DIAG_UNREADABLE_PROJECT] = {"E0187", "the project file is wrong, azur check without --json explains it"},
    [DIAG_EXPORTED_REDEFINITION] = {"E0188", "a method provided by Azur can only be redefined for its own file, remove export"},
    [DIAG_ALIAS_CYCLE] = {"E0189", "a type cannot be defined from itself, only a field of a { name: type } can refer to it"},
    [DIAG_DUPLICATE_CASE] = {"E0190", "this enum already has a case with this name"},
    [DIAG_UNKNOWN_CASE] = {"E0191", "this enum has no such case"},
    [DIAG_CASE_VALUES] = {"E0192", "wrong number of values for case"},
    [DIAG_CASE_PARENTHESES] = {"E0193", "this case carries no value, write it without parentheses"},
    [DIAG_REPEATED_CASE] = {"E0194", "this match already handles this case"},
    [DIAG_MISSING_CASE] = {"E0195", "this match does not cover every case, add the missing ones or an else"},
    [DIAG_WRONG_MATCH] = {"E0196", "wrong type after"},
    [DIAG_ENUM_EQUALITY] = {"E0197", "== does not compare an enum whose cases carry values, use match"},
    [DIAG_CASE_ASSIGNED] = {"E0198", "the case of an enum cannot be changed"},
    [DIAG_USAGE] = {"E0901", "usage: azur COMMAND file.azr\n"
                   "  build   creates the executable (--release at the end: optimized, no contracts)\n"
                   "  run     compiles then runs (the rest is given to the program)\n"
                   "  check   checks without compiling (--json at the end: errors as JSON)\n"
                   "  fmt     formats the file, without changing the program\n"
                   "  --tree  prints the tree\n"
                   "  --llvm  prints the LLVM code\n"
                   "For the packages, in the folder of the project:\n"
                   "  azur init            creates azur.toml and main.azr\n"
                   "  azur add ADDRESS     adds a package: user/repo, user/repo@1.2.0, ../folder\n"
                   "  azur remove NAME     removes a package\n"
                   "  azur install         installs what azur.toml asks for\n"
                   "  azur update [NAME]   moves to the latest compatible versions\n"
                   "For the editors (docs/editors.md):\n"
                   "  azur lsp             answers an editor, on the standard input and output\n"
                   "Also: azur --version, azur --help"},
    [DIAG_CANNOT_READ_FILE] = {"E0902", "cannot read the file"},
    [DIAG_OUT_OF_MEMORY] = {"E0903", "out of memory"},
    [DIAG_INTERNAL] = {"E0904", "internal compiler error"},
    [DIAG_CANNOT_WRITE_FILE] = {"E0905", "cannot write the file"},
    [DIAG_WRONG_EXTENSION] = {"E0906", "the file name must end with .azr"},
    [DIAG_LINKER_FAILED] = {"E0907", "the linker (cc) is missing or failed, no executable created"},
    [DIAG_CANNOT_RUN] = {"E0908", "cannot start the program"},
    [DIAG_WRONG_PROJECT] = {"E0909", "wrong project file"},
    [DIAG_NO_PROJECT] = {"E0910", "no azur.toml in this folder, create it with azur init"},
    [DIAG_WRONG_ADDRESS] = {"E0911", "wrong package address (possible: user/repo@1.2.0, https://..., git@..., or a folder ../name, without spaces nor accents)"},
    [DIAG_CANNOT_FETCH] = {"E0912", "cannot get this package"},
    [DIAG_NO_VERSION] = {"E0913", "this package has no version (a git tag like v1.2.0), write which branch or commit to use, like user/repo@main"},
    [DIAG_PACKAGE_CONFLICT] = {"E0914", "two versions of the same package that cannot replace each other"},
    [DIAG_PACKAGE_NAME] = {"E0915", "wrong package name"},
    [DIAG_PACKAGE_CHANGED] = {"E0916", "this package is not the one azur.lock describes"},
    [DIAG_UNKNOWN_PACKAGE] = {"E0917", "this package is not in the [dependencies] of azur.toml"},
};

// --- Lua habits ---

typedef struct {
    const char *name;
    const char *azur;
} LuaHint;

// What someone who knows Lua or Luau writes out of habit, and its equivalent. Taken
// from real tests with AIs: see docs/ai-test.md.
static const LuaHint lua_hints[] = {
    {"io.read", "read_line()"},
    {"io", "read_line()"},
    {"io.write", "print(x)"},
    {"input", "read_line()"},
    {"tostring", "string(x)"},
    {"tonumber", "s:to_int() or s:to_float()"},
    {"number", "int or float"},
    {"boolean", "bool"},
    {"table", "{T}, {[string]: T}, or type Name = { field: T }"},
    {"dict", "{[string]: T}"},
    {"map", "{[string]: T}"},
    {"pairs", "for key, value in pairs(d) do"},
    {"ipairs", "for i, value in ipairs(t) do"},
    {"list", "{T}"},
    {"array", "{T}"},
    {"table.remove", "t[#t] = nil, or t:remove(position)"},
    {"table.sort", "t:sort() or t:sort(function(a, b) return a < b end)"},
    {"table.insert", "t[#t + 1] = value, or t:insert(position, value)"},
    {"table.concat", "strings:join(separator)"},
    {"concat", "strings:join(separator)"},
    {"len", "#s"},
    {"string.len", "#s"},
    {"string.sub", "s:sub(i, j)"},
    {"string.find", "s:find(text)"},
    {"string.byte", "s:byte(i)"},
    {"string.split", "s:split(separator)"},
    {"string.upper", "s:upper()"},
    {"string.lower", "s:lower()"},
    {"string.rep", "s:rep(count)"},
    {"string.char", "char(byte)"},
    {"string.gsub", "s:replace(old, new)"},
    {"gsub", "s:replace(old, new)"},
    {"strip", "s:trim()"},
    {"string.format", "`{a} {b:format(2)}`, with s:pad_left(length) to align"},
    {"push", "t[#t + 1] = value"},
    {"append", "t[#t + 1] = value"},
    {"pop", "t:remove()"},
    {"split", "s:split(separator)"},
    {"math", "import \"std/math\" as math, at the top of the file"},
    {"time", "import \"std/time\" as time, at the top of the file"},
    {"file", "import \"std/file\" as file, at the top of the file"},
    {"os", "import \"std/os\" as os, at the top of the file"},
    {"json", "import \"std/json\" as json, at the top of the file"},
    {"math.max", "a:max(b)"},
    {"math.min", "a:min(b)"},
    {"math.abs", "x:abs()"},
    {"max", "a:max(b)"},
    {"min", "a:min(b)"},
    {"abs", "x:abs()"},
    {"math.pi", "math.pi()"},
    {"math.huge", "1.0 / 0.0"},
    {"math.floor", "import \"std/math\" as math, at the top of the file"},
    {"math.sqrt", "import \"std/math\" as math, at the top of the file"},
    {"math.random", "import \"std/math\" as math, at the top of the file"},
    {"os.time", "import \"std/time\" as time, then time.now()"},
    {"os.clock", "import \"std/time\" as time, then time.clock()"},
    {"os.date", "import \"std/time\" as time, then time.format(time.now(), pattern)"},
    {"io.open", "import \"std/file\" as file, then file.read(path)"},
    {"io.lines", "import \"std/file\" as file, then file.read(path):split(\"\\n\")"},
    {"assert", "requires after the signature, or if and error(message)"},
    {"require", "import \"file\" as name, at the top of the file"},
    {"os.exit", "import \"std/os\" as os, then os.exit(code)"},
};

// The methods whose name exists in Lua with other arguments.
static const LuaHint argument_hints[] = {
    {"insert", "t[#t + 1] = value, or t:insert(position, value)"},
    {"sort", "t:sort(function(a, b) return a.field < b.field end)"},
};

// NULL if this name is not known.
static const char *find_hint(const LuaHint *hints, size_t count, SourceText name) {
    for (size_t i = 0; i < count; i++) {
        if (strlen(hints[i].name) == name.length &&
            memcmp(hints[i].name, name.start, name.length) == 0) {
            return hints[i].azur;
        }
    }
    return NULL;
}

static const char *find_lua_hint(SourceText name) {
    return find_hint(lua_hints, sizeof(lua_hints) / sizeof(lua_hints[0]), name);
}

// t:map() does not look for the type map, nor c:time() for the module time.
static bool is_type_or_module_hint(const char *hint) {
    return hint[0] == '{' || strncmp(hint, "import", strlen("import")) == 0;
}

// --- JSON ---

static void print_json_text(SourceText text) {
    putchar('"');
    while (text.length > 0) {
        unsigned char c = (unsigned char)text.start[0];
        size_t length = utf8_length(text);

        if (length == 0) {
            // JSON must be valid UTF-8: replacement character.
            fputs("\\ufffd", stdout);
            length = 1;
        } else if (c == '"' || c == '\\') {
            printf("\\%c", c);
        } else if (c < 0x20) {
            printf("\\u%04x", c);
        } else {
            fwrite(text.start, 1, length, stdout);
        }
        text.start += length;
        text.length -= length;
    }
    putchar('"');
}

static SourceText text_of(const char *string) {
    return (SourceText){string, strlen(string)};
}

static void print_json_error(SourcePosition position, const char *code,
                             SourceText message, SourceText suggestion) {
    // A comma separates this error from the previous one.
    fputs(position.diagnostics->count > 0 ? ",\n  {" : "\n  {", stdout);
    printf("\"code\": \"%s\", \"message\": ", code);
    print_json_text(message);
    fputs(", \"file\": ", stdout);
    print_json_text(text_of(position.diagnostics->file));
    printf(", \"line\": %d, \"column\": %d", position.line, position.column);
    if (suggestion.length > 0) {
        fputs(", \"suggestion\": ", stdout);
        print_json_text(suggestion);
    }
    putchar('}');
}

void diagnostics_free(Diagnostics *diagnostics) {
    while (diagnostics->kept != NULL) {
        KeptDiagnostic *next = diagnostics->kept->next;
        free(diagnostics->kept->file);
        free(diagnostics->kept->message);
        free(diagnostics->kept);
        diagnostics->kept = next;
    }
}

void diagnostics_begin(const Diagnostics *diagnostics) {
    if (diagnostics->json) {
        putchar('[');
    }
}

void diagnostics_end(const Diagnostics *diagnostics) {
    if (diagnostics->json) {
        fputs(diagnostics->count > 0 ? "\n]\n" : "]\n", stdout);
    }
}

// --- Writing a message ---

typedef struct {
    SourcePosition position;
    const char *code;
    TextStream message;
    FILE *stream; // That of message.
} Report;

static void start_report(Report *report, SourcePosition position, DiagnosticKind kind) {
    report->position = position;
    report->code = diagnostic_texts[kind].code;
    system_open_text(&report->message);
    report->stream = report->message.stream;
    if (report->stream == NULL) {
        diagnostic_report_tool(DIAG_OUT_OF_MEMORY, NULL);
        exit(EXIT_FAILURE);
    }
    fputs(diagnostic_texts[kind].message, report->stream);
}

// Ends the text of the message. It may move here: keep no pointer into it before this call.
static void close_message(Report *report) {
    if (report->stream != NULL) {
        system_close_text(&report->message);
        report->stream = NULL;
    }
}

// A message may quote text from the source, with control characters that would
// change how the terminal displays it.
static void print_visible(const char *text, size_t length) {
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)text[i];
        fputc(c < 0x20 || c == 0x7F ? '?' : c, stderr);
    }
}

// Takes the text of the message.
static void keep_report(Report *report) {
    Diagnostics *diagnostics = report->position.diagnostics;
    KeptDiagnostic *kept = allocate(sizeof(KeptDiagnostic));
    kept->code = report->code;
    kept->file = format_text("%s", diagnostics->file);
    kept->message = report->message.text;
    kept->line = report->position.line;
    kept->column = report->position.column;
    kept->next = diagnostics->kept;
    diagnostics->kept = kept;
    report->message.text = NULL;
}

// suggestion is the replacement text given in JSON, or an empty text.
static void finish_report(Report *report, SourceText suggestion) {
    SourcePosition position = report->position;
    close_message(report);

    if (position.diagnostics->is_kept) {
        keep_report(report);
    } else if (position.diagnostics->json) {
        SourceText message = {report->message.text, report->message.length};
        print_json_error(position, report->code, message, suggestion);
    } else {
        fprintf(stderr, "%s:%d:%d: error %s: ", position.diagnostics->file,
                position.line, position.column, report->code);
        print_visible(report->message.text, report->message.length);
        fputc('\n', stderr);
    }
    free(report->message.text);
    position.diagnostics->count++;
}

// True if nobody will read this error. It still counts: the program is wrong.
static bool is_ignored(SourcePosition position) {
    if (position.diagnostics->is_muted) {
        position.diagnostics->count++;
    }
    return position.diagnostics->is_muted;
}

static void print_quoted(FILE *stream, SourceText text) {
    unsigned char first = (unsigned char)text.start[0];

    // A control character would be invisible or would garble the terminal.
    if (first < 0x20 || first == 0x7F) {
        fprintf(stream, "byte 0x%02X", first);
        return;
    }
    fputc('\'', stream);
    fwrite(text.start, 1, text.length, stream);
    fputc('\'', stream);
}

// Common ending of the parser messages.
static void finish_syntax_report(Report *report, SourceText found) {
    fputs(" before ", report->stream);
    if (found.length == 0) {
        fputs("the end of the file", report->stream);
    } else {
        print_quoted(report->stream, found);
    }
    finish_report(report, (SourceText){0});
}

// --- Errors ---

void diagnostic_report_source(SourcePosition position, DiagnosticKind kind,
                              SourceText detail) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, kind);
    fputs(": ", report.stream);
    print_quoted(report.stream, detail);
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_syntax(SourcePosition position, DiagnosticKind kind,
                              SourceText found) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, kind);
    finish_syntax_report(&report, found);
}

void diagnostic_report_missing_symbol(SourcePosition position, const char *expected,
                                      SourceText found) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, DIAG_EXPECTED_SYMBOL);
    fprintf(report.stream, "expected '%s'", expected);
    finish_syntax_report(&report, found);
}

void diagnostic_report_missing_end(SourcePosition position,
                                   const char *opener, int opener_line,
                                   SourceText found) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, DIAG_MISSING_END);
    fprintf(report.stream, " '%s' (line %d)", opener, opener_line);
    finish_syntax_report(&report, found);
}

void diagnostic_report_too_deep(SourcePosition position, int maximum) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, DIAG_TOO_DEEP);
    fprintf(report.stream, " (maximum %d levels)", maximum);
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_unknown(SourcePosition position, DiagnosticKind kind,
                               SourceText name, SourceText suggestion) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, kind);
    fputs(": ", report.stream);
    print_quoted(report.stream, name);
    const char *hint = kind != DIAG_UNKNOWN_FIELD ? find_lua_hint(name) : NULL;
    if (kind == DIAG_UNKNOWN_METHOD && hint != NULL && is_type_or_module_hint(hint)) {
        hint = NULL;
    }
    if (hint != NULL) {
        fprintf(report.stream, " (in Azur: %s)", hint);
        suggestion = (SourceText){0}; // A close name would be less useful.
    }
    // In JSON, the suggestion has its own field.
    if (suggestion.length > 0 && !position.diagnostics->json) {
        fputs(", did you mean ", report.stream);
        print_quoted(report.stream, suggestion);
        fputc('?', report.stream);
    }
    finish_report(&report, suggestion);
}

void diagnostic_report_duplicate(SourcePosition position, DiagnosticKind kind,
                                 SourceText name, int first_line) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, kind);
    fputs(": ", report.stream);
    print_quoted(report.stream, name);
    fprintf(report.stream, " (line %d)", first_line);
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_type(SourcePosition position, DiagnosticKind kind,
                            SourceText subject,
                            const char *expected, const char *actual) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, kind);
    fputc(' ', report.stream);
    print_quoted(report.stream, subject);
    fprintf(report.stream, ": expected %s, got %s", expected, actual);
    size_t length = strlen(expected);
    if (strcmp(actual, expected) == 0) {
        fputs(" (two different types with the same name, declared in two files)", report.stream);
    } else if ((strncmp(actual, expected, length) == 0 &&
                strcmp(actual + length, "?") == 0) ||
               (kind == DIAG_NOT_A_FUNCTION && strcmp(expected, "function") != 0)) {
        fputs(" (test it first with ~= nil, in a variable)", report.stream);
    } else if (strcmp(expected, "any") == 0) {
        fputs(" (an any holds an int, float, bool, string, nil or a table {...} written in place)",
              report.stream);
    } else if (kind == DIAG_WRONG_OPERAND && subject.length == 2 &&
               memcmp(subject.start, "or", 2) == 0) {
        fputs(" (a default value, x or value, needs an x of type T? or any)", report.stream);
    } else if (kind == DIAG_WRONG_OPERAND && subject.start[0] == 'a') { // and
        fputs(" (to choose between two values, use if)", report.stream);
    } else if (kind == DIAG_WRONG_ARGUMENT && strcmp(actual, "string") == 0 &&
               (strcmp(expected, "int") == 0 || strcmp(expected, "float") == 0)) {
        fputs(" (to convert: s:to_int() or s:to_float())", report.stream);
    }
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_argument_count(SourcePosition position, SourceText function,
                                      int minimum, int maximum, int actual) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, DIAG_ARGUMENT_COUNT);
    fputc(' ', report.stream);
    print_quoted(report.stream, function);
    if (minimum < maximum) {
        fprintf(report.stream, ": expected %d to %d, got %d", minimum, maximum, actual);
    } else {
        fprintf(report.stream, ": expected %d, got %d", maximum, actual);
    }
    const char *hint =
        find_hint(argument_hints, sizeof(argument_hints) / sizeof(argument_hints[0]), function);
    if (hint != NULL) {
        fprintf(report.stream, " (in Azur: %s)", hint);
    }
    finish_report(&report, (SourceText){0});
}

void diagnostic_report_case_values(SourcePosition position, SourceText name, const char *fields,
                                   int expected, int actual) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, DIAG_CASE_VALUES);
    fputc(' ', report.stream);
    print_quoted(report.stream, name);
    fprintf(report.stream, ": expected %d", expected);
    if (expected > 0) {
        fprintf(report.stream, " (%s)", fields);
    }
    fprintf(report.stream, ", got %d", actual);
    finish_report(&report, (SourceText){0});
}

static void print_comparison(FILE *stream, const Expression *left,
                             const char *comparison, const Expression *right) {
    ast_print_expression(left, stream);
    fprintf(stream, " %s ", comparison);
    ast_print_expression(right, stream);
}

void diagnostic_report_misplaced_not(SourcePosition position,
                                     const Expression *left,
                                     const char *comparison, const char *opposite,
                                     const Expression *right) {
    if (is_ignored(position)) {
        return;
    }
    Report report;
    start_report(&report, position, DIAG_MISPLACED_NOT);
    fputs(" '", report.stream);
    ast_print_expression(left, report.stream);
    fputs("': write instead ", report.stream);

    // The first fix is also the JSON suggestion. After a flush, report.message.length
    // gives its position in the message.
    system_flush_text(&report.message);
    size_t start = report.message.length;
    fputs("not (", report.stream);
    print_comparison(report.stream, left, comparison, right);
    fputc(')', report.stream);
    system_flush_text(&report.message);
    size_t end = report.message.length;

    if (opposite != NULL) {
        fputs(" or ", report.stream);
        print_comparison(report.stream, left, opposite, right);
    }
    close_message(&report);
    finish_report(&report, (SourceText){report.message.text + start, end - start});
}

void diagnostic_report_unreadable_file(Diagnostics *diagnostics) {
    if (!diagnostics->json) {
        diagnostic_report_tool(DIAG_CANNOT_READ_FILE, diagnostics->file);
        diagnostics->count++;
        return;
    }
    // Line and column 0: the error is nowhere in the file.
    Report report;
    start_report(&report, (SourcePosition){diagnostics, 0, 0}, DIAG_CANNOT_READ_FILE);
    finish_report(&report, (SourceText){0});
}

void diagnostic_print_help(void) {
    puts(diagnostic_texts[DIAG_USAGE].message);
}

void diagnostic_report_tool(DiagnosticKind kind, const char *detail) {
    DiagnosticText text = diagnostic_texts[kind];

    fprintf(stderr, "azur: error %s: %s", text.code, text.message);
    if (detail != NULL) {
        fprintf(stderr, ": %s", detail);
    }
    fputc('\n', stderr);
}
