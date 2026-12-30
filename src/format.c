// Role: rewrite a source with a regular layout, for azur fmt.
// Receives: a file read by the parser.
// Produces: the same program, with the same comments and other spaces.
//
// First, x = x + 1 becomes x += 1: this needs the tree. Then the layout works on tokens and
// not on the tree, which keeps neither the comments nor the parentheses. The author's line breaks are kept. Two choices remain to
// be made: the indentation of each line, and the space between two tokens of the same line.

#include "format.h"

#include "diagnostic.h"
#include "files.h"
#include "lexer.h"
#include "memory.h"
#include "parser.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define INDENT_WIDTH 2

// A block, parenthesis, bracket or brace not yet closed.
typedef struct {
    TokenKind kind;
    size_t indent; // Indentation of the line where it opens: that of the line that closes it.
    bool is_type;  // Brace or parenthesis of a type, like {int}: no spaces inside.
    bool has_case; // For a match: its first case is written. What follows is one step further.
} Opening;

typedef struct {
    Text output;
    Opening *openings; // The last one opened is at the end.
    size_t opening_count;
    size_t opening_capacity;
    size_t line_indent;
    Token before_previous;
    Token previous; // Kind TOKEN_END_OF_FILE at the start of the file.
    bool in_declaration;    // After type NAME, up to what opens its type.
    const char *source_end; // Of the text that is laid out.
} Formatter;

// --- Produced text ---

// Starts a line. line_breaks counts the author's line breaks: we keep at
// most one blank line, and none at the start of the file.
static void begin_line(Formatter *formatter, int line_breaks, size_t indent) {
    if (formatter->output.length > 0) {
        text_add(&formatter->output, "\n\n", line_breaks > 1 ? 2 : 1);
    }
    for (size_t i = 0; i < indent * INDENT_WIDTH; i++) {
        text_add(&formatter->output, " ", 1);
    }
    formatter->line_indent = indent;
}

// --- Shortened assignments ---

// Text of the program with shorter assignments, and where we are in the original.
typedef struct {
    Text output;
    const char *position; // Everything before is already in output.
} Shortener;

static bool contains_comment(const char *start, const char *end) {
    for (; start + 1 < end; start++) {
        if (start[0] == '-' && start[1] == '-') {
            return true;
        }
    }
    return false;
}

// For x = x + v, the node of x + v. For x = x .. v .. w too, because the order in which
// pieces are glued does not matter. NULL if the value has another shape.
static const Expression *find_update(const Statement *assign) {
    const Expression *value = assign->value;
    while (value->kind == EXPRESSION_BINARY && value->token.kind == TOKEN_DOT_DOT &&
           value->left->kind == EXPRESSION_BINARY) {
        value = value->left;
    }
    TokenKind operation = value->token.kind;
    if (value != assign->value && operation != TOKEN_DOT_DOT) {
        return NULL; // x = x * 2 .. "a" is not x *= 2 .. "a".
    }
    bool has_short_form = operation == TOKEN_PLUS || operation == TOKEN_MINUS ||
                          operation == TOKEN_STAR || operation == TOKEN_DOT_DOT;
    return value->kind == EXPRESSION_BINARY && has_short_form ? value : NULL;
}

// Is the text from start to end the same place as the one before the = sign? No if it has a
// call, which would run once instead of twice, or a comment, which would be lost. A text with
// values can hide a call.
static bool is_same_place(const Statement *assign, const char *start, const char *end) {
    const char *place = assign->token.start;
    const char *place_end = assign->operator.start;
    Lexer first = lexer_create(place, (size_t)(place_end - place));
    Lexer second = lexer_create(start, (size_t)(end - start));
    while (true) {
        Token left = lexer_next(&first);
        Token right = lexer_next(&second);
        if (left.kind != right.kind || left.length != right.length ||
            memcmp(left.start, right.start, left.length) != 0 ||
            left.kind == TOKEN_LEFT_PAREN || left.kind == TOKEN_TEXT) {
            return false;
        }
        if (left.kind == TOKEN_END_OF_FILE) {
            return !contains_comment(start, end);
        }
    }
}

static void shorten_assign(Shortener *shortener, const Statement *assign) {
    const Expression *update = find_update(assign);
    if (assign->operator.kind != TOKEN_ASSIGN || update == NULL) {
        return;
    }
    const char *after = assign->operator.start + assign->operator.length;
    if (is_same_place(assign, after, update->token.start)) {
        text_add(&shortener->output, shortener->position,
               (size_t)(assign->operator.start - shortener->position));
        text_add(&shortener->output, update->token.start, update->token.length);
        text_add(&shortener->output, "=", 1);
        shortener->position = update->token.start + update->token.length;
    }
}

static void shorten_block(Shortener *shortener, const Statement *statement);

// The assignments of the anonymous functions, in the order of the source.
static void shorten_expression(Shortener *shortener, const Expression *expression) {
    for (; expression != NULL; expression = expression->next) {
        shorten_expression(shortener, expression->left);
        shorten_expression(shortener, expression->entry_key);
        shorten_expression(shortener, expression->arguments);
        shorten_expression(shortener, expression->right);
        if (expression->lambda != NULL) {
            shorten_block(shortener, expression->lambda->body);
        }
    }
}

static void shorten_block(Shortener *shortener, const Statement *statement) {
    for (; statement != NULL; statement = statement->next) {
        shorten_expression(shortener, statement->place);
        if (statement->kind == STATEMENT_ASSIGN) {
            shorten_assign(shortener, statement);
        }
        shorten_expression(shortener, statement->value);
        shorten_expression(shortener, statement->limit);
        shorten_expression(shortener, statement->step);
        shorten_block(shortener, statement->body);
        shorten_block(shortener, statement->else_body);
    }
}

static Text shorten_assignments(const Module *module) {
    Shortener shortener = {.position = module->source};
    const Function *function = module->functions;
    const Statement *global = module->globals;
    while (function != NULL || global != NULL) { // Whichever comes first in the source.
        if (global == NULL ||
            (function != NULL && function->name.start < global->token.start)) {
            shorten_block(&shortener, function->body);
            function = function->next;
        } else {
            shorten_expression(&shortener, global->value);
            global = global->next;
        }
    }
    const char *end = module->source + module->length;
    text_add(&shortener.output, shortener.position, (size_t)(end - shortener.position));
    return shortener.output;
}

// --- Open blocks ---

static const Opening *last_opening(const Formatter *formatter) {
    return formatter->opening_count > 0
               ? &formatter->openings[formatter->opening_count - 1]
               : NULL;
}

static void push_opening(Formatter *formatter, Opening opening) {
    if (formatter->opening_count == formatter->opening_capacity) {
        formatter->opening_capacity = 2 * formatter->opening_capacity + 8;
        Opening *larger = allocate(formatter->opening_capacity * sizeof(Opening));
        if (formatter->opening_count > 0) {
            memcpy(larger, formatter->openings,
                   formatter->opening_count * sizeof(Opening));
        }
        free(formatter->openings);
        formatter->openings = larger;
    }
    formatter->openings[formatter->opening_count] = opening;
    formatter->opening_count++;
}

static bool is_opener(const Formatter *formatter, Token token, Token next) {
    switch (token.kind) {
    case TOKEN_MATCH: // A field can have this name: { match = 1 }.
        return next.kind != TOKEN_ASSIGN && next.kind != TOKEN_COLON;
    case TOKEN_FUNCTION: // extern "m" function has no body and no end.
        return formatter->before_previous.kind != TOKEN_EXTERN;
    case TOKEN_IF:
    case TOKEN_WHILE:
    case TOKEN_FOR:
    case TOKEN_LEFT_PAREN:
    case TOKEN_LEFT_BRACE:
    case TOKEN_LEFT_BRACKET:
        return true;
    default:
        return false;
    }
}

static bool is_closer(TokenKind kind) {
    return kind == TOKEN_END || kind == TOKEN_RIGHT_PAREN || kind == TOKEN_RIGHT_BRACE ||
           kind == TOKEN_RIGHT_BRACKET;
}

// Brace or parenthesis of a type: after ":" or "->", in function {string}.name, or in
// another type, like {{int}}.
static bool opens_type(const Formatter *formatter, Token token) {
    const Opening *outer = last_opening(formatter);
    TokenKind previous = formatter->previous.kind;
    if (token.kind == TOKEN_LEFT_BRACE && previous == TOKEN_FUNCTION) {
        return true;
    }
    if (formatter->in_declaration && previous == TOKEN_ASSIGN) { // type Rows = {{int}}
        size_t length = (size_t)(formatter->source_end - token.start);
        return parser_is_alias(lexer_create(token.start, length));
    }
    return (token.kind == TOKEN_LEFT_BRACE || token.kind == TOKEN_LEFT_PAREN) &&
           (previous == TOKEN_COLON || previous == TOKEN_ARROW ||
            (outer != NULL && outer->is_type));
}

// --- Indentation of a line ---

static size_t content_indent(const Formatter *formatter) {
    const Opening *opening = last_opening(formatter);
    return opening == NULL ? 0 : opening->indent + (opening->has_case ? 2 : 1);
}

static bool is_binary_operator(TokenKind kind) {
    return kind == TOKEN_AND || kind == TOKEN_OR ||
           (kind >= TOKEN_PLUS && kind <= TOKEN_ASSIGN && kind != TOKEN_HASH);
}

// Does this line continue the previous statement? Commas between
// parentheses or braces do not count: their content already has its indentation.
static bool continues_line(const Formatter *formatter, Token token) {
    const Opening *opening = last_opening(formatter);
    bool in_list = opening != NULL && (opening->kind == TOKEN_LEFT_PAREN ||
                                       opening->kind == TOKEN_LEFT_BRACE ||
                                       opening->kind == TOKEN_LEFT_BRACKET);
    TokenKind previous = formatter->previous.kind;
    if (in_list && (previous == opening->kind || previous == TOKEN_COMMA)) {
        return false; // Start of an element, even if it starts with a minus.
    }
    return is_binary_operator(token.kind) || token.kind == TOKEN_DOT ||
           token.kind == TOKEN_COLON || is_binary_operator(previous) ||
           previous == TOKEN_NOT || previous == TOKEN_HASH || previous == TOKEN_DOT ||
           previous == TOKEN_COLON || previous == TOKEN_COMMA || previous == TOKEN_RETURN;
}

static bool is_word_case(Token token) {
    return token.kind == TOKEN_IDENTIFIER && token.length == strlen("case") &&
           memcmp(token.start, "case", token.length) == 0;
}

// Is token the "case" or the "else" of a match? A variable can also be named case: it is then
// alone, or in the middle of an expression.
static bool starts_case(const Formatter *formatter, Token token, Token next) {
    const Opening *opening = last_opening(formatter);
    if (opening == NULL || opening->kind != TOKEN_MATCH) {
        return false;
    }
    if (!is_word_case(token) || next.kind != TOKEN_IDENTIFIER) {
        return token.kind == TOKEN_ELSE;
    }
    if (formatter->previous.kind == TOKEN_RETURN) { // return case, then case Circle
        return !is_word_case(next);
    }
    return formatter->previous.kind != TOKEN_MATCH && !continues_line(formatter, token);
}

static size_t token_indent(const Formatter *formatter, Token token, Token next) {
    if (starts_case(formatter, token, next)) {
        return content_indent(formatter);
    }
    const Opening *opening = last_opening(formatter);
    bool is_middle = token.kind == TOKEN_ELSE || token.kind == TOKEN_ELSEIF ||
                     token.kind == TOKEN_THEN || token.kind == TOKEN_DO;
    bool is_outside = is_closer(token.kind) ||
                      (is_middle && opening != NULL && opening->kind != TOKEN_MATCH);
    if (is_outside && opening != NULL) {
        return opening->indent;
    }
    return content_indent(formatter) + (continues_line(formatter, token) ? 1 : 0);
}

// --- Space between two tokens ---

// After such a token, "(" is a call, "[" an access and "-" a subtraction.
static bool ends_value(TokenKind kind) {
    switch (kind) {
    case TOKEN_IDENTIFIER:
    case TOKEN_INTEGER:
    case TOKEN_FLOAT:
    case TOKEN_STRING:
    case TOKEN_TEXT:
    case TOKEN_TRUE:
    case TOKEN_FALSE:
    case TOKEN_NIL:
    case TOKEN_RIGHT_PAREN:
    case TOKEN_RIGHT_BRACE:
    case TOKEN_RIGHT_BRACKET:
        return true;
    default:
        return false;
    }
}

static bool is_in_type(const Formatter *formatter) {
    const Opening *opening = last_opening(formatter);
    return opening != NULL && opening->is_type;
}

// Depends only on the tokens, never on the author's spaces: a second formatting
// therefore changes nothing. next is the token that follows token.
static bool needs_space(const Formatter *formatter, Token token, Token next) {
    TokenKind previous = formatter->previous.kind;
    switch (token.kind) {
    case TOKEN_COMMA:
    case TOKEN_COLON:
    case TOKEN_DOT:
    case TOKEN_QUESTION:
    case TOKEN_RIGHT_PAREN:
    case TOKEN_RIGHT_BRACKET:
        return false;
    case TOKEN_RIGHT_BRACE:
        return previous != TOKEN_LEFT_BRACE && !is_in_type(formatter);
    default:
        break;
    }
    switch (previous) {
    case TOKEN_LEFT_PAREN:
    case TOKEN_LEFT_BRACKET:
    case TOKEN_DOT:
    case TOKEN_HASH:
        return false;
    case TOKEN_LEFT_BRACE:
        return !is_in_type(formatter);
    case TOKEN_COLON: // string:upper(), but name: string.
        return token.kind != TOKEN_IDENTIFIER || next.kind != TOKEN_LEFT_PAREN;
    case TOKEN_MINUS: // A unary minus sticks to its value, but -- would be a comment.
        return ends_value(formatter->before_previous.kind) || token.kind == TOKEN_MINUS;
    default:
        break;
    }
    bool is_call = previous == TOKEN_TYPE || previous == TOKEN_PCALL ||
                   previous == TOKEN_FUNCTION || ends_value(previous);
    bool can_touch = token.kind == TOKEN_LEFT_PAREN || token.kind == TOKEN_LEFT_BRACKET;
    return !(can_touch && is_call);
}

// --- Walking the source ---

static bool is_blank(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Writes the comment placed at start, and returns its end.
static const char *write_comment(Formatter *formatter, const char *start, const char *end,
                                 int line_breaks) {
    const char *line_end = start;
    while (line_end < end && *line_end != '\n') {
        line_end++;
    }
    const char *last = line_end;
    while (is_blank(last[-1])) {
        last--;
    }
    if (formatter->output.length == 0 || line_breaks > 0) {
        begin_line(formatter, line_breaks, content_indent(formatter));
    } else {
        text_add(&formatter->output, " ", 1);
    }
    text_add(&formatter->output, start, (size_t)(last - start));
    return line_end;
}

// Writes the comments placed between two tokens. Returns the number of line breaks
// between the last comment, or the previous token, and the token that follows.
static int write_comments(Formatter *formatter, const char *start, const char *end) {
    int line_breaks = 0;
    while (start < end) {
        if (*start == '-') {
            start = write_comment(formatter, start, end, line_breaks);
            line_breaks = 0;
        } else {
            line_breaks += *start == '\n';
            start++;
        }
    }
    return line_breaks;
}

static void write_token(Formatter *formatter, Token token, Token next, int line_breaks) {
    if (formatter->output.length == 0 || line_breaks > 0) {
        begin_line(formatter, line_breaks, token_indent(formatter, token, next));
    } else if (needs_space(formatter, token, next)) {
        text_add(&formatter->output, " ", 1);
    }
    text_add(&formatter->output, token.start, token.length);

    if (is_closer(token.kind) && formatter->opening_count > 0) {
        formatter->opening_count--;
    } else if (is_opener(formatter, token, next)) {
        push_opening(formatter, (Opening){.kind = token.kind,
                                          .indent = formatter->line_indent,
                                          .is_type = opens_type(formatter, token)});
    }
    if (token.kind == TOKEN_TYPE) {
        formatter->in_declaration = next.kind == TOKEN_IDENTIFIER;
    } else if (formatter->previous.kind == TOKEN_ASSIGN) {
        formatter->in_declaration = false;
    }
    formatter->before_previous = formatter->previous;
    formatter->previous = token;
}

// --- Verification ---

static bool has_same_tokens(const char *source, size_t length, const Text *text) {
    Lexer first = lexer_create(source, length);
    Lexer second = lexer_create(text->bytes, text->length);
    Token left;
    do {
        left = lexer_next(&first);
        Token right = lexer_next(&second);
        if (left.kind != right.kind || left.length != right.length ||
            memcmp(left.start, right.start, left.length) != 0) {
            return false;
        }
    } while (left.kind != TOKEN_END_OF_FILE);
    return true;
}

// Compares everything except spaces: the comments, which the lexer does not give, are
// therefore all there.
static bool has_same_characters(const char *source, size_t length,
                                const Text *text) {
    size_t i = 0;
    size_t j = 0;
    while (true) {
        while (i < length && is_blank(source[i])) {
            i++;
        }
        while (j < text->length && is_blank(text->bytes[j])) {
            j++;
        }
        if (i == length || j == text->length) {
            return i == length && j == text->length;
        }
        if (source[i] != text->bytes[j]) {
            return false;
        }
        i++;
        j++;
    }
}

// Returns the end of the last token written.
static const char *write_tokens(Formatter *formatter, Lexer *lexer) {
    const char *position = lexer->current;
    Token token = lexer_next(lexer);
    while (token.kind != TOKEN_END_OF_FILE) {
        Token next = lexer_next(lexer);
        if (token.kind == TOKEN_DOT) { // Always a name, even x.type or x.match.
            next.kind = TOKEN_IDENTIFIER;
        }
        bool is_case = starts_case(formatter, token, next);
        if (is_case) { // The comments above a case are aligned with it.
            formatter->openings[formatter->opening_count - 1].has_case = false;
        }
        int line_breaks = write_comments(formatter, position, token.start);
        write_token(formatter, token, next, line_breaks);
        if (is_case) {
            formatter->openings[formatter->opening_count - 1].has_case = true;
        }
        position = token.start + token.length;
        token = next;
    }
    return position;
}

static Text lay_out(const char *source, size_t length) {
    Formatter formatter = {0};
    text_add(&formatter.output, "", 0); // An empty file gives an empty text, not NULL.
    Lexer lexer = lexer_create(source, length);
    length -= (size_t)(lexer.current - source); // The lexer can skip a mark at the start.
    source = lexer.current;
    formatter.source_end = source + length;
    const char *position = write_tokens(&formatter, &lexer);
    write_comments(&formatter, position, source + length);
    if (formatter.output.length > 0) {
        text_add(&formatter.output, "\n", 1);
    }
    free(formatter.openings);

    // The author's file is about to be replaced: better to stop than to damage it.
    if (!has_same_tokens(source, length, &formatter.output) ||
        !has_same_characters(source, length, &formatter.output)) {
        diagnostic_report_tool(DIAG_INTERNAL, "azur fmt");
        exit(EXIT_FAILURE);
    }
    return formatter.output;
}

Text format_module(const Module *module) {
    Text shortened = shorten_assignments(module);
    Text result = lay_out(shortened.bytes, shortened.length);
    free(shortened.bytes);
    if (uses_crlf(module->source)) { // Written by a Windows editor: it stays so.
        char *text = copy_with_line_ends(result.bytes, &result.length, true);
        free(result.bytes);
        result.bytes = text;
    }
    return result;
}

// --- A line being written ---

// The start of the last function before the line, so that an "end" forgotten above it does not
// matter.
static size_t find_function(const char *source, size_t line_start) {
    for (size_t start = line_start; start > 0;) {
        start--; // The line break that ends the line above.
        while (start > 0 && source[start - 1] != '\n') {
            start--;
        }
        Lexer lexer = lexer_create(source + start, line_start - start);
        Token token = lexer_next(&lexer);
        bool is_function = token.kind == TOKEN_FUNCTION || token.kind == TOKEN_EXPORT;
        if (is_function && token.start == source + start) {
            return start;
        }
    }
    return 0;
}

bool format_line_indent(const char *source, size_t length, size_t line_start, size_t *indent) {
    const char *line = source + line_start;
    const char *line_end = memchr(line, '\n', length - line_start);
    Lexer lexer = lexer_create(line, line_end != NULL ? (size_t)(line_end - line)
                                                     : length - line_start);
    Token token = lexer_next(&lexer);
    Token next = lexer_next(&lexer);
    if (is_word_case(token) && next.kind == TOKEN_END_OF_FILE) {
        next = (Token){.kind = TOKEN_IDENTIFIER, .start = ""}; // Its name is about to come.
    }

    size_t start = find_function(source, line_start);
    Formatter formatter = {.source_end = line};
    Lexer before = lexer_create(source + start, line_start - start);
    write_tokens(&formatter, &before);
    bool is_case = starts_case(&formatter, token, next);
    if (is_case) {
        formatter.openings[formatter.opening_count - 1].has_case = false;
    }
    *indent = token_indent(&formatter, token, next);
    free(formatter.openings);
    free(formatter.output.bytes);
    return is_word_case(token) || token.kind == TOKEN_ELSE || token.kind == TOKEN_ELSEIF ||
           token.kind == TOKEN_END;
}
