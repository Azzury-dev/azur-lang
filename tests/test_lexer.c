// Role: test the lexer alone.
// Receives: nothing, the strings to split are in this file.
// Produces: the failures on stderr, and exit code 1 if there are any.

#include "lexer.h"

#include <stdio.h>
#include <string.h>

// Each test function returns its number of failures.

static int fail(const char *source, const char *expected, const char *actual) {
    fprintf(stderr, "FAILED for '%s': expected %s, got %s\n",
            source, expected, actual);
    return 1;
}

// Checks that source gives exactly the expected kinds. The expected list
// ends with TOKEN_END_OF_FILE.
static int check_kinds(const char *source, const TokenKind *expected) {
    Lexer lexer = lexer_create(source, strlen(source));

    for (size_t i = 0;; i++) {
        Token token = lexer_next(&lexer);
        if (token.kind != expected[i]) {
            return fail(source, token_kind_name(expected[i]),
                        token_kind_name(token.kind));
        }
        if (token.kind == TOKEN_END_OF_FILE) {
            return 0;
        }
    }
}

static int check_integer(const char *source, int64_t expected) {
    Lexer lexer = lexer_create(source, strlen(source));
    Token token = lexer_next(&lexer);

    if (token.kind != TOKEN_INTEGER || token.int_value != expected) {
        return fail(source, "this integer", token_kind_name(token.kind));
    }
    return 0;
}

// Checks the kind of the first error and the length of the faulty text.
static int check_error(const char *source, DiagnosticKind expected, size_t length) {
    Lexer lexer = lexer_create(source, strlen(source));
    Token token = lexer_next(&lexer);

    if (token.kind != TOKEN_ERROR) {
        return fail(source, "error", token_kind_name(token.kind));
    }
    if (token.error != expected || token.length != length) {
        return fail(source, "another error", "a wrong kind or length");
    }
    return 0;
}

static int test_names_exist(void) {
    int failures = 0;
    for (int kind = 0; kind < TOKEN_KIND_COUNT; kind++) {
        if (token_kind_name((TokenKind)kind) == NULL) {
            fprintf(stderr, "FAILED: token %d has no name\n", kind);
            failures++;
        }
    }
    return failures;
}

static int test_keywords(void) {
    return check_kinds(
        "and as break do else elseif end ensures export extern false for function if import in local nil not or pcall requires return then true type weak while continue const enum match repeat until",
        (TokenKind[]){TOKEN_AND, TOKEN_AS, TOKEN_BREAK, TOKEN_DO, TOKEN_ELSE, TOKEN_ELSEIF, TOKEN_END,
                      TOKEN_ENSURES, TOKEN_EXPORT,
                      TOKEN_EXTERN, TOKEN_FALSE, TOKEN_FOR, TOKEN_FUNCTION, TOKEN_IF, TOKEN_IMPORT, TOKEN_IN, TOKEN_LOCAL, TOKEN_NIL, TOKEN_NOT,
                      TOKEN_OR, TOKEN_PCALL, TOKEN_REQUIRES, TOKEN_RETURN, TOKEN_THEN, TOKEN_TRUE, TOKEN_TYPE,
                      TOKEN_WEAK, TOKEN_WHILE, TOKEN_CONTINUE,
                      TOKEN_CONST, TOKEN_ENUM, TOKEN_MATCH, TOKEN_REPEAT, TOKEN_UNTIL,
                      TOKEN_END_OF_FILE});
}

static int test_identifiers(void) {
    // A name that contains a keyword stays a name. So do int and print:
    // the checker is the one that will give them a meaning.
    return check_kinds(
        "x _a b2 ending If int print",
        (TokenKind[]){TOKEN_IDENTIFIER, TOKEN_IDENTIFIER, TOKEN_IDENTIFIER,
                      TOKEN_IDENTIFIER, TOKEN_IDENTIFIER, TOKEN_IDENTIFIER,
                      TOKEN_IDENTIFIER, TOKEN_END_OF_FILE});
}

static int test_symbols(void) {
    int failures = check_kinds(
        "+ - * / // % .. # == ~= < <= > >= = ( ) , : { } . ? [ ]",
        (TokenKind[]){TOKEN_PLUS, TOKEN_MINUS, TOKEN_STAR, TOKEN_SLASH,
                      TOKEN_SLASH_SLASH, TOKEN_PERCENT, TOKEN_DOT_DOT, TOKEN_HASH, TOKEN_EQUAL_EQUAL, TOKEN_NOT_EQUAL, TOKEN_LESS, TOKEN_LESS_EQUAL,
                      TOKEN_GREATER, TOKEN_GREATER_EQUAL, TOKEN_ASSIGN,
                      TOKEN_LEFT_PAREN, TOKEN_RIGHT_PAREN, TOKEN_COMMA, TOKEN_COLON,
                      TOKEN_LEFT_BRACE, TOKEN_RIGHT_BRACE, TOKEN_DOT, TOKEN_QUESTION,
                      TOKEN_LEFT_BRACKET, TOKEN_RIGHT_BRACKET,
                      TOKEN_END_OF_FILE});
    // Without spaces: the longest symbol wins, the shorter one stays separate.
    failures += check_kinds("1..2", (TokenKind[]){TOKEN_INTEGER, TOKEN_DOT_DOT,
                                                  TOKEN_INTEGER, TOKEN_END_OF_FILE});
    failures += check_kinds(
        "a<=-7//2",
        (TokenKind[]){TOKEN_IDENTIFIER, TOKEN_LESS_EQUAL, TOKEN_MINUS, TOKEN_INTEGER,
                      TOKEN_SLASH_SLASH, TOKEN_INTEGER, TOKEN_END_OF_FILE});
    return failures;
}

static int test_spaces_and_comments(void) {
    int failures = 0;
    failures += check_kinds("", (TokenKind[]){TOKEN_END_OF_FILE});
    failures += check_kinds(" \t\r\n", (TokenKind[]){TOKEN_END_OF_FILE});
    failures += check_kinds("-- end without line break", (TokenKind[]){TOKEN_END_OF_FILE});
    failures += check_kinds("1 -- café @ \"\n- 2",
                            (TokenKind[]){TOKEN_INTEGER, TOKEN_MINUS, TOKEN_INTEGER,
                                          TOKEN_END_OF_FILE});
    return failures;
}

static int test_integers(void) {
    int failures = 0;
    failures += check_integer("0", 0);
    failures += check_integer("007", 7);
    failures += check_integer("9223372036854775807", INT64_MAX);
    return failures;
}

static int check_float(const char *source, double expected) {
    Lexer lexer = lexer_create(source, strlen(source));
    Token token = lexer_next(&lexer);

    if (token.kind != TOKEN_FLOAT || token.float_value != expected ||
        token.length != strlen(source)) {
        return fail(source, "this float", token_kind_name(token.kind));
    }
    return 0;
}

static int test_floats(void) {
    int failures = 0;
    failures += check_float("3.14", 3.14);
    failures += check_float("0.5", 0.5);
    failures += check_float("1e9", 1e9);
    failures += check_float("1E+3", 1000.0);
    failures += check_float("2.5e-3", 0.0025);
    return failures;
}

static int check_string(const char *source, const char *expected) {
    Lexer lexer = lexer_create(source, strlen(source));
    Token token = lexer_next(&lexer);
    char content[64];

    if (token.kind != TOKEN_STRING) {
        return fail(source, "string", token_kind_name(token.kind));
    }
    content[decode_string(token, content)] = '\0';
    return strcmp(content, expected) == 0 ? 0 : fail(source, expected, content);
}

static int test_strings(void) {
    int failures = 0;
    failures += check_string("\"\"", "");
    failures += check_string("\"café -- // 'x'\"", "café -- // 'x'");
    failures += check_string("\"a\\n\\t\\\"\\\\b\" c", "a\n\t\"\\b");
    failures += check_error("\"abc", DIAG_UNTERMINATED_STRING, 4);
    failures += check_error("\"abc\\\"", DIAG_UNTERMINATED_STRING, 6);
    failures += check_error("\"abc\\", DIAG_UNTERMINATED_STRING, 5);
    failures += check_error("\"ab\ncd\"", DIAG_UNTERMINATED_STRING, 3);
    failures += check_error("\"a\\qb\"", DIAG_UNKNOWN_ESCAPE, 2);
    failures += check_error("\"a\xFF\"", DIAG_INVALID_CHARACTER, 1);
    // A UTF-16 half code and an overlong encoding: forbidden in UTF-8.
    failures += check_error("\"\xED\xA0\x80\"", DIAG_INVALID_CHARACTER, 1);
    failures += check_error("\"\xC0\xAF\"", DIAG_INVALID_CHARACTER, 1);
    // Reading resumes after the faulty string, not in the middle.
    failures += check_kinds("\"\\q\\w\" 1", (TokenKind[]){TOKEN_ERROR, TOKEN_INTEGER,
                                                        TOKEN_END_OF_FILE});
    return failures;
}

static int test_errors(void) {
    int failures = 0;
    failures += check_error("9223372036854775808", DIAG_INTEGER_TOO_LARGE, 19);
    failures += check_error("99999999999999999999999", DIAG_INTEGER_TOO_LARGE, 23);
    failures += check_error("12abc", DIAG_MALFORMED_NUMBER, 5);
    failures += check_error("1e999", DIAG_FLOAT_TOO_LARGE, 5);
    failures += check_error("1.", DIAG_MALFORMED_NUMBER, 2);
    failures += check_error("1e", DIAG_MALFORMED_NUMBER, 2);
    failures += check_error("1.5.2", DIAG_MALFORMED_NUMBER, 5);
    failures += check_error("2.5x", DIAG_MALFORMED_NUMBER, 4);
    failures += check_error("~", DIAG_UNEXPECTED_CHARACTER, 1);
    failures += check_error("@", DIAG_UNEXPECTED_CHARACTER, 1);
    failures += check_error("é", DIAG_UNEXPECTED_CHARACTER, 2);
    // The lexer resumes after an error.
    failures += check_kinds("@ 1", (TokenKind[]){TOKEN_ERROR, TOKEN_INTEGER,
                                                 TOKEN_END_OF_FILE});
    return failures;
}

// A null byte in the middle of the file is an error, not the end of the program.
static int test_null_byte(void) {
    const char source[] = {'\0', 'x'};
    Lexer lexer = lexer_create(source, sizeof(source));
    TokenKind first = lexer_next(&lexer).kind;
    TokenKind second = lexer_next(&lexer).kind;

    if (first != TOKEN_ERROR || second != TOKEN_IDENTIFIER) {
        return fail("\\0x", "error then identifier", token_kind_name(first));
    }
    return 0;
}

static int test_positions(void) {
    const char *source = "local x\n  -- note\n  é y";
    const int expected[][2] = {{1, 1}, {1, 7}, {3, 3}, {3, 5}, {3, 6}};
    Lexer lexer = lexer_create(source, strlen(source));
    int failures = 0;

    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
        Token token = lexer_next(&lexer);
        if (token.line != expected[i][0] || token.column != expected[i][1]) {
            fprintf(stderr, "FAILED position: expected %d:%d, got %d:%d\n",
                    expected[i][0], expected[i][1], token.line, token.column);
            failures++;
        }
    }
    return failures;
}

int main(void) {
    int failures = 0;
    failures += test_names_exist();
    failures += test_keywords();
    failures += test_identifiers();
    failures += test_symbols();
    failures += test_spaces_and_comments();
    failures += test_integers();
    failures += test_floats();
    failures += test_strings();
    failures += test_errors();
    failures += test_null_byte();
    failures += test_positions();

    if (failures > 0) {
        fprintf(stderr, "lexer: %d failure(s)\n", failures);
        return 1;
    }
    printf("lexer: OK\n");
    return 0;
}
