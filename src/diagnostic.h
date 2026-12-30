// Role: print the errors of the compiler.
// Receives: the kind of error, its position and the text concerned.
// Produces: a message on stderr, or JSON on stdout.

#ifndef AZUR_DIAGNOSTIC_H
#define AZUR_DIAGNOSTIC_H

#include <stdbool.h>
#include <stddef.h>

// Each kind has its stable code and its message in diagnostic.c.
typedef enum {
    DIAG_UNEXPECTED_CHARACTER,
    DIAG_INTEGER_TOO_LARGE,
    DIAG_MALFORMED_NUMBER,
    DIAG_FLOAT_TOO_LARGE,
    DIAG_UNTERMINATED_STRING,
    DIAG_UNKNOWN_ESCAPE,
    DIAG_INVALID_CHARACTER,
    DIAG_UNTERMINATED_TEXT,
    DIAG_EXPECTED_SYMBOL,
    DIAG_EXPECTED_NAME,
    DIAG_EXPECTED_TYPE,
    DIAG_EXPECTED_EXPRESSION,
    DIAG_EXPECTED_STATEMENT,
    DIAG_EXPECTED_ASSIGN_OR_CALL,
    DIAG_RETURN_NOT_LAST,
    DIAG_MISSING_END,
    DIAG_EXPECTED_DECLARATION,
    DIAG_TOO_DEEP,
    DIAG_BREAK_NOT_LAST,
    DIAG_CALL_WITH_DOT,
    DIAG_EXPECTED_LIBRARY,
    DIAG_LUA_FUNCTION,
    DIAG_WRONG_ARRAY_TYPE,
    DIAG_PARAMETER_WITHOUT_TYPE,
    DIAG_FOR_IN,
    DIAG_PCALL_IN_EXPRESSION,
    DIAG_SEVERAL_VARIABLES,
    DIAG_PCALL_ARGUMENTS,
    DIAG_MISPLACED_CONTRACT,
    DIAG_IMPORT_NOT_FIRST,
    DIAG_WRONG_EXPORT,
    DIAG_EXPECTED_PATH,
    DIAG_EMPTY_VALUE,
    DIAG_CONTINUE_NOT_LAST,
    DIAG_RESERVED_WORD,
    DIAG_EXPECTED_CASE,
    DIAG_QUALIFIED_CASE,
    DIAG_UNKNOWN_VARIABLE,
    DIAG_UNKNOWN_FUNCTION,
    DIAG_UNKNOWN_TYPE,
    DIAG_DUPLICATE_VARIABLE,
    DIAG_DUPLICATE_FUNCTION,
    DIAG_REDEFINED_BUILTIN,
    DIAG_MISSING_MAIN,
    DIAG_WRONG_MAIN,
    DIAG_WRONG_OPERAND,
    DIAG_WRONG_CONDITION,
    DIAG_WRONG_VALUE,
    DIAG_WRONG_ARGUMENT,
    DIAG_WRONG_RETURN,
    DIAG_ARGUMENT_COUNT,
    DIAG_NO_RESULT,
    DIAG_UNEXPECTED_RETURN_VALUE,
    DIAG_MISSING_RETURN_VALUE,
    DIAG_MISSING_RETURN,
    DIAG_MISPLACED_NOT,
    DIAG_NAME_OF_FUNCTION,
    DIAG_BREAK_OUTSIDE_LOOP,
    DIAG_COUNTER_ASSIGNED,
    DIAG_WRONG_BOUND,
    DIAG_DUPLICATE_TYPE,
    DIAG_ALIAS_CYCLE,
    DIAG_DUPLICATE_CASE,
    DIAG_UNKNOWN_CASE,
    DIAG_CASE_VALUES,
    DIAG_CASE_PARENTHESES,
    DIAG_REPEATED_CASE,
    DIAG_MISSING_CASE,
    DIAG_WRONG_MATCH,
    DIAG_ENUM_EQUALITY,
    DIAG_CASE_ASSIGNED,
    DIAG_REDEFINED_TYPE,
    DIAG_DUPLICATE_FIELD,
    DIAG_UNKNOWN_FIELD,
    DIAG_MISSING_FIELD,
    DIAG_UNNAMED_FIELD,
    DIAG_TABLE_WITHOUT_TYPE,
    DIAG_UNEXPECTED_TABLE,
    DIAG_WRONG_FIELD_VALUE,
    DIAG_WRONG_FIELD_OWNER,
    DIAG_DOUBLE_OPTIONAL,
    DIAG_NIL_WITHOUT_TYPE,
    DIAG_ARRAY_OF_OPTIONAL,
    DIAG_NAMED_ELEMENT,
    DIAG_WRONG_ELEMENT,
    DIAG_WRONG_INDEXED,
    DIAG_WRONG_INDEX,
    DIAG_WRONG_SELF,
    DIAG_METHOD_IS_FIELD,
    DIAG_UNKNOWN_METHOD,
    DIAG_WRONG_RECEIVER,
    DIAG_C_TYPE_OUTSIDE,
    DIAG_NOT_A_C_TYPE,
    DIAG_WRONG_LIBRARY,
    DIAG_OPTIONAL_RECEIVER,
    DIAG_RESERVED_EXTERN,
    DIAG_CALL_IN_GLOBAL,
    DIAG_PROVIDED_METHOD,
    DIAG_GLOBAL_TOO_EARLY,
    DIAG_PCALL_FUNCTION,
    DIAG_PCALL_NO_RESULT,
    DIAG_PCALL_OUTSIDE,
    DIAG_IMPORT_NOT_FOUND,
    DIAG_IMPORT_CYCLE,
    DIAG_DUPLICATE_IMPORT,
    DIAG_NAME_OF_MODULE,
    DIAG_PRIVATE,
    DIAG_UNKNOWN_IN_MODULE,
    DIAG_METHOD_CONFLICT,
    DIAG_DIFFERENT_EXTERN,
    DIAG_WRONG_KEY_TYPE,
    DIAG_DICTIONARY_OF_OPTIONAL,
    DIAG_WRONG_KEY,
    DIAG_ENTRY_WITHOUT_KEY,
    DIAG_WRONG_PAIRS,
    DIAG_WRONG_WEAK,
    DIAG_UNKNOWN_ANY,
    DIAG_OPTIONAL_ANY,
    DIAG_DICTIONARY_FIELD,
    DIAG_WRONG_TEXT_VALUE,
    DIAG_CONTINUE_OUTSIDE_LOOP,
    DIAG_NOT_A_FUNCTION,
    DIAG_FUNCTION_VALUE,
    DIAG_UNKNOWN_PARAMETER_TYPE,
    DIAG_FUNCTION_ASSIGNED,
    DIAG_PACKAGE_NOT_INSTALLED,
    DIAG_PACKAGE_MODIFIED,
    DIAG_IMPORT_OUTSIDE,
    DIAG_LIBRARY_NOT_DECLARED,
    DIAG_CALLBACK_CAPTURES,
    DIAG_BOOL_DEFAULT,
    DIAG_MODULE_VALUE,
    DIAG_NIL_RESULT,
    DIAG_UNREADABLE_PROJECT,
    DIAG_EXPORTED_REDEFINITION,
    DIAG_USAGE,
    DIAG_CANNOT_READ_FILE,
    DIAG_OUT_OF_MEMORY,
    DIAG_INTERNAL,
    DIAG_CANNOT_WRITE_FILE,
    DIAG_WRONG_EXTENSION,
    DIAG_LINKER_FAILED,
    DIAG_CANNOT_RUN,
    DIAG_WRONG_PROJECT,
    DIAG_NO_PROJECT,
    DIAG_WRONG_ADDRESS,
    DIAG_CANNOT_FETCH,
    DIAG_NO_VERSION,
    DIAG_PACKAGE_CONFLICT,
    DIAG_PACKAGE_NAME,
    DIAG_PACKAGE_CHANGED,
    DIAG_UNKNOWN_PACKAGE,
} DiagnosticKind;

// An error kept in memory, for azur lsp.
typedef struct KeptDiagnostic KeptDiagnostic;
struct KeptDiagnostic {
    const char *code;
    char *file;
    char *message;
    int line;
    int column;
    KeptDiagnostic *next;
};

// The errors of one compilation. To be surrounded by diagnostics_begin and
// diagnostics_end, which open and close the JSON array.
typedef struct {
    const char *file;
    bool json;
    bool is_kept;  // Nothing is printed: the errors go into kept.
    bool is_muted; // The next errors are ignored. Only used with is_kept.
    KeptDiagnostic *kept; // The last one first. To free with diagnostics_free.
    int count; // Number of errors already reported.
} Diagnostics;

void diagnostics_free(Diagnostics *diagnostics);

void diagnostics_begin(const Diagnostics *diagnostics);
void diagnostics_end(const Diagnostics *diagnostics);

typedef struct {
    Diagnostics *diagnostics;
    int line;
    int column;
} SourcePosition;

// Piece of the source file. It does not end with '\0', because it points directly
// into the file: hence its length.
typedef struct {
    const char *start;
    size_t length;
} SourceText;

// Defined in ast.h, which itself depends on this file.
struct Expression;

// Simple error, which only quotes the faulty text.
void diagnostic_report_source(SourcePosition position, DiagnosticKind kind,
                              SourceText detail);

// Parser error: something is missing before found. An empty text means the end of
// the file.
void diagnostic_report_syntax(SourcePosition position, DiagnosticKind kind,
                              SourceText found);

// Like the previous one, when a specific symbol is missing.
void diagnostic_report_missing_symbol(SourcePosition position, const char *expected,
                                      SourceText found);

// Special case of the forgotten end: recalls which block was left open.
void diagnostic_report_missing_end(SourcePosition position,
                                   const char *opener, int opener_line,
                                   SourceText found);

// Program nested too deeply for the compiler.
void diagnostic_report_too_deep(SourcePosition position, int maximum);

// Unknown name. suggestion is the closest name, or an empty text.
void diagnostic_report_unknown(SourcePosition position, DiagnosticKind kind,
                               SourceText name, SourceText suggestion);

// Name already declared at line first_line.
void diagnostic_report_duplicate(SourcePosition position, DiagnosticKind kind,
                                 SourceText name, int first_line);

// Wrong type. subject is what requires the expected type: an operator, a variable,
// a function...
void diagnostic_report_type(SourcePosition position, DiagnosticKind kind,
                            SourceText subject,
                            const char *expected, const char *actual);

void diagnostic_report_argument_count(SourcePosition position, SourceText function,
                                      int minimum, int maximum, int actual);

// Wrong number of values for the case name. fields lists the wanted ones: "width, height".
void diagnostic_report_case_values(SourcePosition position, SourceText name, const char *fields,
                                   int expected, int actual);

// not a == b, with numbers. opposite is the opposite comparison, ~= here, or NULL if
// there is none.
void diagnostic_report_misplaced_not(SourcePosition position,
                                     const struct Expression *left,
                                     const char *comparison, const char *opposite,
                                     const struct Expression *right);

// The source file itself cannot be read.
void diagnostic_report_unreadable_file(Diagnostics *diagnostics);

// azur --help.
void diagnostic_print_help(void);

// Error unrelated to the source code, always as text. detail may be NULL.
void diagnostic_report_tool(DiagnosticKind kind, const char *detail);

#endif
