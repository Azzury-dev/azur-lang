// Role: say what surrounds the cursor, for azur lsp.
// Receives: a text, even faulty, and an offset.
// Produces: the word being written, what comes before it, and the call around it.

#include "cursor.h"

#include "memory.h"

#include <stdlib.h>
#include <string.h>

typedef enum {
    OPENING_CALL,  // The parenthesis of a call.
    OPENING_VALUE, // Another parenthesis, a bracket or a brace.
    OPENING_BLOCK, // function, if, while, for or match, up to its end.
} OpeningKind;

// What is not closed before the cursor.
typedef struct Opening Opening;
struct Opening {
    OpeningKind kind;
    Token called; // For a call.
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

static void open_group(Scan *scan, OpeningKind kind, Token called) {
    Opening *opening = allocate(sizeof(Opening));
    opening->kind = kind;
    opening->called = called;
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

// Closes what the author forgot to close inside the nearest block.
static void close_values(Scan *scan) {
    while (scan->innermost != NULL && scan->innermost->kind != OPENING_BLOCK) {
        close_group(scan);
    }
}

static bool is_called(const CursorPlace *place) {
    TokenKind previous = place->previous.kind;
    return (previous == TOKEN_IDENTIFIER || previous == TOKEN_TYPE) &&
           place->before_previous.kind != TOKEN_FUNCTION;
}

// These words are never directly inside the arguments of a call.
static bool starts_statement(TokenKind kind) {
    return kind == TOKEN_LOCAL || kind == TOKEN_IF || kind == TOKEN_FOR || kind == TOKEN_WHILE ||
           kind == TOKEN_MATCH || kind == TOKEN_RETURN || kind == TOKEN_THEN ||
           kind == TOKEN_DO || kind == TOKEN_END;
}

static bool starts_block(TokenKind kind) {
    return kind == TOKEN_FUNCTION || kind == TOKEN_IF || kind == TOKEN_FOR ||
           kind == TOKEN_WHILE || kind == TOKEN_MATCH;
}

static void add_keyword(Scan *scan, Token token) {
    if (token.column == 1) { // A new declaration, whatever is wrong before.
        while (scan->innermost != NULL) {
            close_group(scan);
        }
    }
    if (token.kind == TOKEN_MATCH && scan->innermost != NULL &&
        scan->innermost->kind == OPENING_VALUE) {
        return; // The field of a table: { match = 1 }.
    }
    if (starts_statement(token.kind)) {
        close_values(scan);
    }
    if (starts_block(token.kind)) {
        open_group(scan, OPENING_BLOCK, (Token){0});
    } else if (token.kind == TOKEN_END) {
        close_group(scan);
    }
}

static void add_token(Scan *scan, Token token) {
    CursorPlace *place = &scan->place;
    switch (token.kind) {
    case TOKEN_LEFT_PAREN:
        open_group(scan, is_called(place) ? OPENING_CALL : OPENING_VALUE, place->previous);
        break;
    case TOKEN_LEFT_BRACE:
    case TOKEN_LEFT_BRACKET:
        open_group(scan, OPENING_VALUE, (Token){0});
        break;
    case TOKEN_RIGHT_PAREN:
    case TOKEN_RIGHT_BRACE:
    case TOKEN_RIGHT_BRACKET:
        if (scan->innermost != NULL && scan->innermost->kind != OPENING_BLOCK) {
            close_group(scan);
        }
        break;
    case TOKEN_COMMA:
        if (scan->innermost != NULL) {
            scan->innermost->commas++;
        }
        break;
    default:
        if (place->previous.kind != TOKEN_DOT) { // Always a name, even x.end or x.match.
            add_keyword(scan, token);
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
    // In f(1, { 2, the table is a part of the second argument of f.
    const Opening *opening = scan.innermost;
    while (opening != NULL && opening->kind == OPENING_VALUE) {
        opening = opening->outer;
    }
    if (opening != NULL && opening->kind == OPENING_CALL) {
        place->called = opening->called;
        place->argument = opening->commas;
    }
    while (scan.innermost != NULL) {
        close_group(&scan);
    }
    return *place;
}
