// Role: first step, split the text into tokens.
// Receives: the content of an .azr file.
// Produces: one token per call to lexer_next, up to TOKEN_END_OF_FILE.
//
// The lexer prints nothing: an error becomes a TOKEN_ERROR, which
// the caller reports with diagnostic.c.

#include "lexer.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *text;
    TokenKind kind;
} Keyword;

static const Keyword keywords[] = {
    {"and", TOKEN_AND},       {"as", TOKEN_AS},
    {"break", TOKEN_BREAK},   {"continue", TOKEN_CONTINUE},
    {"export", TOKEN_EXPORT},
    {"import", TOKEN_IMPORT}, {"in", TOKEN_IN},
    {"weak", TOKEN_WEAK},
    {"do", TOKEN_DO},         {"for", TOKEN_FOR},
    {"else", TOKEN_ELSE},     {"elseif", TOKEN_ELSEIF},
    {"end", TOKEN_END},       {"ensures", TOKEN_ENSURES},
    {"extern", TOKEN_EXTERN}, {"requires", TOKEN_REQUIRES},
    {"false", TOKEN_FALSE},
    {"function", TOKEN_FUNCTION}, {"if", TOKEN_IF},
    {"local", TOKEN_LOCAL},   {"nil", TOKEN_NIL},
    {"not", TOKEN_NOT},
    {"or", TOKEN_OR},         {"pcall", TOKEN_PCALL},
    {"return", TOKEN_RETURN},
    {"then", TOKEN_THEN},     {"true", TOKEN_TRUE},
    {"type", TOKEN_TYPE},     {"while", TOKEN_WHILE},
    {"enum", TOKEN_ENUM},     {"match", TOKEN_MATCH},
    // Reserved for a future version.
    {"const", TOKEN_CONST},   {"repeat", TOKEN_REPEAT},
    {"until", TOKEN_UNTIL},
};

static const char *const token_names[TOKEN_KIND_COUNT] = {
    [TOKEN_END_OF_FILE] = "end of file",
    [TOKEN_ERROR] = "error",
    [TOKEN_IDENTIFIER] = "identifier",
    [TOKEN_INTEGER] = "integer",
    [TOKEN_FLOAT] = "float",
    [TOKEN_STRING] = "string",
    [TOKEN_TEXT] = "text with values",
    [TOKEN_AND] = "and",
    [TOKEN_AS] = "as",
    [TOKEN_BREAK] = "break",
    [TOKEN_CONTINUE] = "continue",
    [TOKEN_DO] = "do",
    [TOKEN_ELSE] = "else",
    [TOKEN_ELSEIF] = "elseif",
    [TOKEN_END] = "end",
    [TOKEN_ENSURES] = "ensures",
    [TOKEN_ENUM] = "enum",
    [TOKEN_EXPORT] = "export",
    [TOKEN_EXTERN] = "extern",
    [TOKEN_FALSE] = "false",
    [TOKEN_FOR] = "for",
    [TOKEN_FUNCTION] = "function",
    [TOKEN_IF] = "if",
    [TOKEN_IMPORT] = "import",
    [TOKEN_IN] = "in",
    [TOKEN_LOCAL] = "local",
    [TOKEN_MATCH] = "match",
    [TOKEN_NIL] = "nil",
    [TOKEN_NOT] = "not",
    [TOKEN_OR] = "or",
    [TOKEN_PCALL] = "pcall",
    [TOKEN_REQUIRES] = "requires",
    [TOKEN_RETURN] = "return",
    [TOKEN_THEN] = "then",
    [TOKEN_TRUE] = "true",
    [TOKEN_TYPE] = "type",
    [TOKEN_WEAK] = "weak",
    [TOKEN_WHILE] = "while",
    [TOKEN_CONST] = "const",
    [TOKEN_REPEAT] = "repeat",
    [TOKEN_UNTIL] = "until",
    [TOKEN_PLUS] = "+",
    [TOKEN_MINUS] = "-",
    [TOKEN_STAR] = "*",
    [TOKEN_SLASH] = "/",
    [TOKEN_SLASH_SLASH] = "//",
    [TOKEN_PERCENT] = "%",
    [TOKEN_DOT_DOT] = "..",
    [TOKEN_HASH] = "#",
    [TOKEN_EQUAL_EQUAL] = "==",
    [TOKEN_NOT_EQUAL] = "~=",
    [TOKEN_LESS] = "<",
    [TOKEN_LESS_EQUAL] = "<=",
    [TOKEN_GREATER] = ">",
    [TOKEN_GREATER_EQUAL] = ">=",
    [TOKEN_PLUS_ASSIGN] = "+=",
    [TOKEN_MINUS_ASSIGN] = "-=",
    [TOKEN_STAR_ASSIGN] = "*=",
    [TOKEN_DOT_DOT_ASSIGN] = "..=",
    [TOKEN_ASSIGN] = "=",
    [TOKEN_LEFT_PAREN] = "(",
    [TOKEN_RIGHT_PAREN] = ")",
    [TOKEN_COMMA] = ",",
    [TOKEN_COLON] = ":",
    [TOKEN_LEFT_BRACE] = "{",
    [TOKEN_RIGHT_BRACE] = "}",
    [TOKEN_DOT] = ".",
    [TOKEN_LEFT_BRACKET] = "[",
    [TOKEN_RIGHT_BRACKET] = "]",
    [TOKEN_QUESTION] = "?",
    [TOKEN_ARROW] = "->",
};

const char *token_kind_name(TokenKind kind) {
    return token_names[kind];
}

SourceText token_text(Token token) {
    return (SourceText){token.start, token.length};
}

// --- Characters ---
// We do not use ctype.h: its result depends on the system's locale.

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool is_name_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_name_part(char c) {
    return is_name_start(c) || is_digit(c);
}

// In UTF-8, an accented character takes several bytes. All but the
// first have the binary form 10xxxxxx.
static bool is_utf8_continuation(char c) {
    return ((unsigned char)c & 0xC0) == 0x80;
}

size_t utf8_length(SourceText text) {
    const unsigned char *bytes = (const unsigned char *)text.start;
    unsigned char first = bytes[0];
    if (first < 0x80) {
        return 1;
    }

    // 0x80 to 0xC1 and above 0xF4 never start a valid character.
    size_t length = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : 2;
    if (first < 0xC2 || first > 0xF4 || length > text.length) {
        return 0;
    }
    for (size_t i = 1; i < length; i++) {
        if (!is_utf8_continuation(text.start[i])) {
            return 0;
        }
    }
    // Overlong encodings, half-codes reserved for UTF-16, and codes that are too large.
    bool forbidden = (first == 0xE0 && bytes[1] < 0xA0) ||
                     (first == 0xED && bytes[1] > 0x9F) ||
                     (first == 0xF0 && bytes[1] < 0x90) ||
                     (first == 0xF4 && bytes[1] > 0x8F);
    return forbidden ? 0 : length;
}

// --- Reading ---

static bool is_at_end(const Lexer *lexer) {
    return lexer->current == lexer->end;
}

// Character located at offset from the current character, or '\0' after the end.
static char peek(const Lexer *lexer, size_t offset) {
    size_t remaining = (size_t)(lexer->end - lexer->current);
    return offset < remaining ? lexer->current[offset] : '\0';
}

static void advance(Lexer *lexer) {
    char c = *lexer->current;
    lexer->current++;

    if (c == '\n') {
        lexer->line++;
        lexer->column = 1;
    } else if (!is_utf8_continuation(c)) {
        lexer->column++;
    }
}

// Advances only if the current character is the expected one.
static bool match(Lexer *lexer, char expected) {
    if (is_at_end(lexer) || *lexer->current != expected) {
        return false;
    }
    advance(lexer);
    return true;
}

// A line ends with \n, or with \r\n on Windows.
static bool is_line_end(const Lexer *lexer) {
    return is_at_end(lexer) || *lexer->current == '\n' ||
           (*lexer->current == '\r' && lexer->current + 1 < lexer->end &&
            lexer->current[1] == '\n');
}

static void skip_comment(Lexer *lexer) {
    while (!is_line_end(lexer)) {
        advance(lexer);
    }
}

static void skip_spaces_and_comments(Lexer *lexer) {
    while (!is_at_end(lexer)) {
        char c = *lexer->current;

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance(lexer);
        } else if (c == '-' && peek(lexer, 1) == '-') {
            skip_comment(lexer);
        } else {
            return;
        }
    }
}

// --- Tokens ---
// A token starts with begin_token (position), then ends with
// finish_token or finish_error (kind and length).

static Token begin_token(const Lexer *lexer) {
    Token token = {0};
    token.start = lexer->current;
    token.line = lexer->line;
    token.column = lexer->column;
    return token;
}

static Token finish_token(const Lexer *lexer, Token token, TokenKind kind) {
    token.kind = kind;
    token.end_column = lexer->column;
    token.length = (size_t)(lexer->current - token.start);
    return token;
}

static Token finish_error(const Lexer *lexer, Token token, DiagnosticKind error) {
    token.error = error;
    return finish_token(lexer, token, TOKEN_ERROR);
}

static TokenKind find_name_kind(const char *text, size_t length) {
    size_t count = sizeof(keywords) / sizeof(keywords[0]);

    for (size_t i = 0; i < count; i++) {
        if (strlen(keywords[i].text) == length &&
            memcmp(keywords[i].text, text, length) == 0) {
            return keywords[i].kind;
        }
    }
    return TOKEN_IDENTIFIER;
}

static Token scan_name(Lexer *lexer, Token token) {
    while (is_name_part(peek(lexer, 0))) {
        advance(lexer);
    }
    size_t length = (size_t)(lexer->current - token.start);
    return finish_token(lexer, token, find_name_kind(token.start, length));
}

static void skip_digits(Lexer *lexer) {
    while (is_digit(peek(lexer, 0))) {
        advance(lexer);
    }
}

static Token finish_integer(const Lexer *lexer, Token token) {
    int64_t value = 0;

    for (const char *c = token.start; c < lexer->current; c++) {
        int digit = *c - '0';
        // We test before computing: in C, overflowing a signed integer
        // is undefined behavior.
        if (value > (INT64_MAX - digit) / 10) {
            return finish_error(lexer, token, DIAG_INTEGER_TOO_LARGE);
        }
        value = value * 10 + digit;
    }
    token.int_value = value;
    return finish_token(lexer, token, TOKEN_INTEGER);
}

static Token finish_float(const Lexer *lexer, Token token) {
    // strtod stops by itself after the number, whose form is already checked.
    token.float_value = strtod(token.start, NULL);
    if (isinf(token.float_value)) {
        return finish_error(lexer, token, DIAG_FLOAT_TOO_LARGE);
    }
    return finish_token(lexer, token, TOKEN_FLOAT);
}

// integer: 42; float: 3.14, 1e9, 1.5e-3
static Token scan_number(Lexer *lexer, Token token) {
    bool is_float = false;
    skip_digits(lexer);

    if (peek(lexer, 0) == '.' && is_digit(peek(lexer, 1))) {
        is_float = true;
        advance(lexer);
        skip_digits(lexer);
    }
    if (peek(lexer, 0) == 'e' || peek(lexer, 0) == 'E') {
        size_t sign = peek(lexer, 1) == '+' || peek(lexer, 1) == '-' ? 1 : 0;
        if (is_digit(peek(lexer, 1 + sign))) {
            is_float = true;
            advance(lexer); // The e, then the sign or the first digit.
            advance(lexer);
            skip_digits(lexer);
        }
    }

    // "12abc", "1e" or "1.": a typo, not a number followed
    // by something else. "1..2" is accepted: .. is an operator.
    bool lonely_point = peek(lexer, 0) == '.' && peek(lexer, 1) != '.';
    if (is_name_start(peek(lexer, 0)) || lonely_point) {
        while (is_name_part(peek(lexer, 0)) || peek(lexer, 0) == '.') {
            advance(lexer);
        }
        return finish_error(lexer, token, DIAG_MALFORMED_NUMBER);
    }
    return is_float ? finish_float(lexer, token) : finish_integer(lexer, token);
}

// Character designated by an escape like \n, or '\0' if it does not exist.
static char escaped_character(char letter) {
    switch (letter) {
    case 'n':
        return '\n';
    case 't':
        return '\t';
    case 'r':
        return '\r';
    case '"':
    case '`':
    case '{':
    case '\\':
        return letter;
    default:
        return '\0';
    }
}

// Reads a character of a string, escape included. Returns false if it is
// invalid.
static bool scan_string_character(Lexer *lexer, DiagnosticKind *error) {
    if (*lexer->current == '\\') {
        advance(lexer);
        *error = DIAG_UNKNOWN_ESCAPE;
        if (is_line_end(lexer)) {
            return false; // The string is not closed: the caller will report it.
        }
    } else {
        *error = DIAG_INVALID_CHARACTER;
    }

    bool is_escape = *error == DIAG_UNKNOWN_ESCAPE;
    char c = *lexer->current;
    SourceText rest = {lexer->current, (size_t)(lexer->end - lexer->current)};
    size_t length = utf8_length(rest);
    for (size_t i = 0; i < (length > 0 ? length : 1); i++) {
        advance(lexer);
    }
    // The null byte is refused, because it marks the end of a string in C.
    return is_escape ? escaped_character(c) != '\0' : length > 0 && c != '\0';
}

// An invalid character does not cut the reading: resuming in the middle of the string
// would give other unrelated errors.
static Token scan_string(Lexer *lexer, Token token) {
    Token first_error = {0};
    advance(lexer);

    while (!is_line_end(lexer) && *lexer->current != '"') {
        Token character = begin_token(lexer);
        DiagnosticKind error;
        bool valid = scan_string_character(lexer, &error);
        if (!valid && first_error.start == NULL) {
            first_error = finish_error(lexer, character, error);
        }
    }
    if (!match(lexer, '"')) {
        return finish_error(lexer, token, DIAG_UNTERMINATED_STRING);
    }
    return first_error.start != NULL ? first_error
                                     : finish_token(lexer, token, TOKEN_STRING);
}

// Reads up to the next value or the end of the text, and stops on { or `. Returns false if
// neither is on this line. The first invalid character is stored in error, which stays
// empty otherwise.
static bool skip_piece(Lexer *lexer, Token *error) {
    while (!is_line_end(lexer)) {
        if (*lexer->current == '`' || *lexer->current == '{') {
            return true;
        }
        Token character = begin_token(lexer);
        DiagnosticKind kind;
        bool valid = scan_string_character(lexer, &kind);
        if (!valid && error->start == NULL) {
            *error = finish_error(lexer, character, kind);
        }
    }
    return false;
}

// Skips the value of a text, from its { to its }. Returns false if it is not closed on this
// line. A text inside the value is refused: it would be hard to read.
static bool skip_value(Lexer *lexer, Token *error) {
    int depth = 0;
    do {
        while (peek(lexer, 0) == ' ' || peek(lexer, 0) == '\t') {
            advance(lexer);
        }
        char c = peek(lexer, 0);
        bool is_comment = c == '-' && peek(lexer, 1) == '-';
        if (is_at_end(lexer) || c == '`' || c == '\r' || c == '\n' || is_comment) {
            return false;
        }
        Token token = lexer_next(lexer);
        if (token.kind == TOKEN_ERROR && error->start == NULL) {
            *error = token;
        }
        depth += token.kind == TOKEN_LEFT_BRACE;
        depth -= token.kind == TOKEN_RIGHT_BRACE;
    } while (depth > 0);
    return true;
}

// Skips the rest of the line: what it holds would give other unrelated errors.
static Token finish_open_text(Lexer *lexer, Token token) {
    while (!is_line_end(lexer)) {
        advance(lexer);
    }
    return finish_error(lexer, token, DIAG_UNTERMINATED_TEXT);
}

// The whole text is a single token: only the parser looks inside.
static Token scan_text(Lexer *lexer, Token token) {
    Token first_error = {0};
    advance(lexer);
    while (true) {
        if (!skip_piece(lexer, &first_error)) {
            return finish_open_text(lexer, token);
        }
        if (match(lexer, '`')) {
            return first_error.start != NULL ? first_error
                                             : finish_token(lexer, token, TOKEN_TEXT);
        }
        if (!skip_value(lexer, &first_error)) {
            return finish_open_text(lexer, token);
        }
    }
}

Token lexer_next_piece(Lexer *lexer) {
    Token piece = begin_token(lexer);
    Token error = {0}; // Already reported by scan_text.
    advance(lexer);
    skip_piece(lexer, &error);
    advance(lexer);
    return finish_token(lexer, piece, TOKEN_STRING);
}

size_t decode_string(Token token, char *output) {
    const char *end = token.start + token.length - 1; // The closing quote.
    size_t length = 0;

    for (const char *c = token.start + 1; c < end; c++) {
        if (*c == '\\') {
            c++;
            output[length] = escaped_character(*c);
        } else {
            output[length] = *c;
        }
        length++;
    }
    return length;
}

static Token scan_unexpected(Lexer *lexer, Token token) {
    // We take the whole UTF-8 character, to display it correctly.
    while (is_utf8_continuation(peek(lexer, 0))) {
        advance(lexer);
    }
    return finish_error(lexer, token, DIAG_UNEXPECTED_CHARACTER);
}

// The symbol already read, followed or not by =.
static Token scan_with_equal(Lexer *lexer, Token token, TokenKind with_equal,
                             TokenKind alone) {
    return finish_token(lexer, token, match(lexer, '=') ? with_equal : alone);
}

static Token scan_symbol(Lexer *lexer, Token token) {
    char c = *lexer->current;
    advance(lexer);

    switch (c) {
    case '%': return finish_token(lexer, token, TOKEN_PERCENT);
    case '#': return finish_token(lexer, token, TOKEN_HASH);
    case '(': return finish_token(lexer, token, TOKEN_LEFT_PAREN);
    case ')': return finish_token(lexer, token, TOKEN_RIGHT_PAREN);
    case ',': return finish_token(lexer, token, TOKEN_COMMA);
    case ':': return finish_token(lexer, token, TOKEN_COLON);
    case '?': return finish_token(lexer, token, TOKEN_QUESTION);
    case '[': return finish_token(lexer, token, TOKEN_LEFT_BRACKET);
    case ']': return finish_token(lexer, token, TOKEN_RIGHT_BRACKET);
    case '{': return finish_token(lexer, token, TOKEN_LEFT_BRACE);
    case '}': return finish_token(lexer, token, TOKEN_RIGHT_BRACE);
    case '+':
        return scan_with_equal(lexer, token, TOKEN_PLUS_ASSIGN, TOKEN_PLUS);
    case '-':
        if (match(lexer, '>')) {
            return finish_token(lexer, token, TOKEN_ARROW);
        }
        return scan_with_equal(lexer, token, TOKEN_MINUS_ASSIGN, TOKEN_MINUS);
    case '*':
        return scan_with_equal(lexer, token, TOKEN_STAR_ASSIGN, TOKEN_STAR);
    case '.':
        if (match(lexer, '.')) {
            return scan_with_equal(lexer, token, TOKEN_DOT_DOT_ASSIGN, TOKEN_DOT_DOT);
        }
        return finish_token(lexer, token, TOKEN_DOT);
    case '/':
        if (match(lexer, '/')) {
            return finish_token(lexer, token, TOKEN_SLASH_SLASH);
        }
        return finish_token(lexer, token, TOKEN_SLASH);
    case '=':
        return scan_with_equal(lexer, token, TOKEN_EQUAL_EQUAL, TOKEN_ASSIGN);
    case '~':
        if (match(lexer, '=')) {
            return finish_token(lexer, token, TOKEN_NOT_EQUAL);
        }
        return scan_unexpected(lexer, token);
    case '<':
        return scan_with_equal(lexer, token, TOKEN_LESS_EQUAL, TOKEN_LESS);
    case '>':
        return scan_with_equal(lexer, token, TOKEN_GREATER_EQUAL, TOKEN_GREATER);
    default:
        return scan_unexpected(lexer, token);
    }
}

// Some Windows editors start a file with this invisible mark.
#define UTF8_MARK "\xEF\xBB\xBF"

Lexer lexer_create(const char *source, size_t length) {
    size_t mark_length = strlen(UTF8_MARK);
    if (length >= mark_length && memcmp(source, UTF8_MARK, mark_length) == 0) {
        source += mark_length;
        length -= mark_length;
    }
    Lexer lexer = {
        .current = source,
        .end = source + length,
        .line = 1,
        .column = 1,
    };
    return lexer;
}

Token lexer_next(Lexer *lexer) {
    skip_spaces_and_comments(lexer);
    Token token = begin_token(lexer);

    if (is_at_end(lexer)) {
        return finish_token(lexer, token, TOKEN_END_OF_FILE);
    }

    char c = *lexer->current;
    if (is_name_start(c)) {
        return scan_name(lexer, token);
    }
    if (is_digit(c)) {
        return scan_number(lexer, token);
    }
    if (c == '"') {
        return scan_string(lexer, token);
    }
    if (c == '`') {
        return scan_text(lexer, token);
    }
    return scan_symbol(lexer, token);
}
