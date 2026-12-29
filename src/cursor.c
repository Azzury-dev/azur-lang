// Role: say what surrounds the cursor, for azur lsp.
// Receives: a text, even faulty, and an offset.
// Produces: the word being written, what comes before it, and the call around it.

#include "cursor.h"

#include "memory.h"

#include <stdlib.h>
#include <string.h>

// A parenthesis, a bracket or a brace not closed before the cursor.
typedef struct Opening Opening;
struct Opening {
    Token called; // Length 0 if it is not a call.
    int commas;
    Opening *outer;
};

typedef struct {
    CursorPlace place;
    const char *cursor;
    Opening *innermost;
} Scan;

static bool is_name_character(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_';
}

// --- Openings ---

static void open_group(Scan *scan, TokenKind kind) {
    Token previous = scan->place.previous;
    bool is_call = kind == TOKEN_LEFT_PAREN &&
                   (previous.kind == TOKEN_IDENTIFIER || previous.kind == TOKEN_TYPE) &&
                   scan->place.before_previous.kind != TOKEN_FUNCTION;
    Opening *opening = allocate(sizeof(Opening));
    opening->called = is_call ? previous : (Token){0};
    opening->outer = scan->innermost;
    scan->innermost = opening;
}

static void close_group(Scan *scan) {
    Opening *closed = scan->innermost;
    if (closed != NULL) {
        scan->innermost = closed->outer;
        free(closed);
    }
}

// These words are never inside the arguments of a call, except in an anonymous function: what
// is still open before them was forgotten by the author.
static bool starts_statement(TokenKind kind) {
    return kind == TOKEN_LOCAL || kind == TOKEN_IF || kind == TOKEN_FOR || kind == TOKEN_WHILE ||
           kind == TOKEN_RETURN || kind == TOKEN_THEN || kind == TOKEN_DO || kind == TOKEN_END;
}

static void add_token(Scan *scan, Token token) {
    CursorPlace *place = &scan->place;
    switch (token.kind) {
    case TOKEN_LEFT_PAREN:
    case TOKEN_LEFT_BRACE:
    case TOKEN_LEFT_BRACKET:
        open_group(scan, token.kind);
        break;
    case TOKEN_RIGHT_PAREN:
    case TOKEN_RIGHT_BRACE:
    case TOKEN_RIGHT_BRACKET:
        close_group(scan);
        break;
    case TOKEN_COMMA:
        if (scan->innermost != NULL) {
            scan->innermost->commas++;
        }
        break;
    default:
        while (starts_statement(token.kind) && scan->innermost != NULL) {
            close_group(scan);
        }
        break;
    }
    bool is_same_line = token.line == place->previous.line;
    place->is_in_extern = token.kind == TOKEN_EXTERN || (place->is_in_extern && is_same_line);
    place->before_previous = place->previous;
    place->previous = token;
}

// --- Tokens before the cursor ---

static bool scan_text(Scan *scan, Token text);

// Reads up to the cursor, or up to the } that closes a value of a text if is_value. Returns
// true once the cursor is reached.
static bool scan_tokens(Scan *scan, Lexer *lexer, bool is_value) {
    int depth = 0;
    while (true) {
        Token token = lexer_next(lexer);
        if (token.kind == TOKEN_END_OF_FILE || token.start >= scan->place.word) {
            return true;
        }
        depth += token.kind == TOKEN_LEFT_BRACE;
        depth -= token.kind == TOKEN_RIGHT_BRACE;
        if (is_value && depth < 0) {
            lexer->current = token.start; // Back on the }.
            lexer->column = token.column;
            return false;
        }
        const char *end = token.start + token.length;
        bool is_open = token.kind == TOKEN_ERROR && token.error == DIAG_UNTERMINATED_STRING;
        if (scan->cursor < end || (is_open && scan->cursor == end)) {
            if (token.kind == TOKEN_TEXT) {
                return scan_text(scan, token);
            }
            scan->place.is_outside = true;
            scan->place.string = token.start[0] == '"' ? token : (Token){0};
            return true;
        }
        add_token(scan, token);
    }
}

// The cursor is inside this text: in its characters, or in one of its values. The lexer reads
// it piece by piece, as in parse_text.
static bool scan_text(Scan *scan, Token text) {
    Lexer lexer = {.current = text.start,
                   .end = text.start + text.length,
                   .line = text.line,
                   .column = text.column};
    while (true) {
        Token piece = lexer_next_piece(&lexer);
        const char *end = piece.start + piece.length;
        if (scan->cursor < end || end[-1] == '`') {
            scan->place.is_outside = true;
            return true;
        }
        if (scan_tokens(scan, &lexer, true)) {
            return true;
        }
    }
}

// Between the last token and the word, there are only spaces and comments.
static bool is_in_comment(const char *start, const char *word) {
    bool is_comment = false;
    for (const char *c = start; c < word; c++) {
        is_comment = *c != '\n' && (is_comment || (c[0] == '-' && c + 1 < word && c[1] == '-'));
    }
    return is_comment;
}

CursorPlace cursor_look(const char *text, size_t length, size_t offset) {
    Scan scan = {.cursor = text + offset};
    scan.place.word = scan.cursor;
    while (scan.place.word > text && is_name_character(scan.place.word[-1])) {
        scan.place.word--;
    }
    Lexer lexer = lexer_create(text, length);
    const char *start = lexer.current;
    scan_tokens(&scan, &lexer, false);

    CursorPlace *place = &scan.place;
    const char *previous_end = place->previous.kind == TOKEN_END_OF_FILE
                                   ? start
                                   : place->previous.start + place->previous.length;
    if (!place->is_outside && previous_end < place->word) {
        place->is_outside = is_in_comment(previous_end, place->word);
        size_t gap = (size_t)(place->word - previous_end);
        place->is_first_of_line = memchr(previous_end, '\n', gap) != NULL;
    }
    place->is_first_of_line = place->is_first_of_line ||
                              place->previous.kind == TOKEN_END_OF_FILE;
    place->is_in_extern = place->is_in_extern && !place->is_first_of_line;
    bool is_number = place->word < scan.cursor && *place->word >= '0' && *place->word <= '9';
    place->is_outside = place->is_outside || is_number;
    if (scan.innermost != NULL) {
        place->called = scan.innermost->called;
        place->argument = scan.innermost->commas;
    }
    while (scan.innermost != NULL) {
        close_group(&scan);
    }
    return *place;
}
