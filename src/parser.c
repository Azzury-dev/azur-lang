// Role: second step, build the program's tree.
// Receives: the content of an .azr file, which it has the lexer split.
// Produces: a filled Module, or errors in diagnostics.
//
// There is one function per grammar rule. Each looks at the current
// token, consumes its own and returns a node.
//
// At the first syntax error, the current token becomes the end of the file.
// All the functions in progress then finish by themselves, without having
// to test for a failure after each call. The incomplete tree is thrown away at the end.
//
// For azur lsp (is_tolerant), the tree of a faulty file is useful too. The functions in progress
// finish in the same way, but only up to the block or the file around: it then calls resume,
// which gives back the tokens from the next line that can start something.

#include "parser.h"

#include <string.h>

typedef struct {
    Diagnostics *diagnostics;
    Lexer lexer;
    Token previous; // Last token consumed.
    Token current;  // Next token to consume.
    int match_depth; // Number of match around the current token.
    int depth; // Number of blocks and expressions being read.
    int tallest; // Height of the tallest expression of the function being read.
    Type *element; // For parser_parse_instance: what T and K designate. Otherwise NULL.
    Type *key;
    bool has_lambda; // An anonymous function was read in the function being read.
    TypeList *types; // Receives all the types created.
    const Module *module; // File being read.
    const Lexer *after_text; // While reading a value of a text: where the text ends.
    bool is_tolerant; // Continue after an error: see resume.
    bool is_stopped;  // After an error, before resume.
    Token stopped_at; // The token where the error was found.
} Parser;

// --- Tokens ---

// Next valid token. The lexer's errors are reported then skipped.
static Token next_valid_token(Parser *parser) {
    Token token = lexer_next(&parser->lexer);

    while (token.kind == TOKEN_ERROR) {
        SourcePosition position = {parser->diagnostics, token.line, token.column};
        diagnostic_report_source(position, token.error, token_text(token));
        token = lexer_next(&parser->lexer);
    }
    return token;
}

static void advance(Parser *parser) {
    if (parser->is_stopped) {
        return; // As at the end of the file.
    }
    parser->previous = parser->current;
    parser->current = next_valid_token(parser);
}

static bool check(const Parser *parser, TokenKind kind) {
    return parser->current.kind == kind;
}

// Consumes the current token only if it is of the wanted kind.
static bool match(Parser *parser, TokenKind kind) {
    if (!check(parser, kind)) {
        return false;
    }
    advance(parser);
    return true;
}

// --- Errors ---

// Position of the current token, if it is itself the fault or if the omission is just
// before it. But if it starts another line, the omission is at the end of the
// previous line: we then show what follows the last token consumed.
static SourcePosition error_position(const Parser *parser, DiagnosticKind kind) {
    Token previous = parser->previous;
    Token current = parser->current;
    bool current_is_wrong = kind == DIAG_EXPECTED_STATEMENT ||
                            kind == DIAG_EXPECTED_DECLARATION;

    if (current_is_wrong || current.line == previous.line) {
        return (SourcePosition){parser->diagnostics, current.line, current.column};
    }
    return (SourcePosition){parser->diagnostics, previous.line, previous.end_column};
}

static void leave_text(Parser *parser) {
    if (parser->after_text != NULL) { // The end of a text is not made of tokens.
        parser->lexer = *parser->after_text;
        parser->after_text = NULL;
        parser->current = next_valid_token(parser);
    }
}

// Reads the rest of the file without analyzing it, to still report the
// lexer errors found in it.
static void skip_file(Parser *parser) {
    leave_text(parser);
    while (!check(parser, TOKEN_END_OF_FILE)) {
        parser->current = next_valid_token(parser);
    }
}

static void stop_parsing(Parser *parser) {
    if (!parser->is_tolerant) {
        skip_file(parser);
        return;
    }
    leave_text(parser);
    if (!parser->is_stopped && !check(parser, TOKEN_END_OF_FILE)) {
        parser->is_stopped = true;
        parser->stopped_at = parser->current;
        parser->current = (Token){.kind = TOKEN_END_OF_FILE,
                                  .start = parser->current.start,
                                  .line = parser->current.line,
                                  .column = parser->current.column,
                                  .end_column = parser->current.column};
    }
}

// After a first error, the following ones are often only its effect: we do not
// report them.
static bool has_error(const Parser *parser) {
    return parser->diagnostics->count > 0;
}

// Azur does not use these words yet. They are refused so that a future version can use them
// without breaking programs.
static bool is_reserved_word(TokenKind kind) {
    return kind == TOKEN_CONST || kind == TOKEN_REPEAT || kind == TOKEN_UNTIL;
}

// Returns false if the current token is not a reserved word. Otherwise, "expected a name"
// would not say why this word is refused.
static bool report_reserved_word(const Parser *parser) {
    Token token = parser->current;
    if (!is_reserved_word(token.kind)) {
        return false;
    }
    SourcePosition position = {parser->diagnostics, token.line, token.column};
    diagnostic_report_source(position, DIAG_RESERVED_WORD, token_text(token));
    return true;
}

static void report_syntax_error(Parser *parser, DiagnosticKind kind) {
    if (!has_error(parser) && !report_reserved_word(parser)) {
        diagnostic_report_syntax(error_position(parser, kind), kind,
                                 token_text(parser->current));
    }
    stop_parsing(parser);
}

// The words that Azur adds to those of Lua can still name a field: { type = 1 }, x.type. They
// are frequent in JSON.
static bool can_name_field(TokenKind kind) {
    switch (kind) {
    case TOKEN_IDENTIFIER:
    case TOKEN_AS:
    case TOKEN_CONST:
    case TOKEN_CONTINUE:
    case TOKEN_ENSURES:
    case TOKEN_ENUM:
    case TOKEN_EXPORT:
    case TOKEN_EXTERN:
    case TOKEN_IMPORT:
    case TOKEN_MATCH:
    case TOKEN_PCALL:
    case TOKEN_REQUIRES:
    case TOKEN_TYPE:
    case TOKEN_WEAK:
        return true;
    default:
        return false;
    }
}

static void expect(Parser *parser, TokenKind kind) {
    if (match(parser, kind)) {
        return;
    }
    // In a table, { a = 1 match = 2 } lacks a comma: match is allowed there.
    bool is_field = kind == TOKEN_RIGHT_BRACE && can_name_field(parser->current.kind);
    if (!has_error(parser) && (is_field || !report_reserved_word(parser))) {
        diagnostic_report_missing_symbol(error_position(parser, DIAG_EXPECTED_SYMBOL),
                                         token_kind_name(kind),
                                         token_text(parser->current));
    }
    stop_parsing(parser);
}

// opener is the keyword of the block to close: function, if, while or for.
static void expect_end(Parser *parser, Token opener) {
    if (match(parser, TOKEN_END)) {
        return;
    }
    if (!has_error(parser) && !report_reserved_word(parser)) {
        diagnostic_report_missing_end(error_position(parser, DIAG_MISSING_END),
                                      token_kind_name(opener.kind), opener.line,
                                      token_text(parser->current));
    }
    stop_parsing(parser);
}

static Token expect_name(Parser *parser) {
    Token token = parser->current;
    if (!match(parser, TOKEN_IDENTIFIER)) {
        report_syntax_error(parser, DIAG_EXPECTED_NAME);
    }
    return token;
}

static Token expect_field_name(Parser *parser) {
    Token name = parser->current;
    if (!can_name_field(name.kind)) {
        return expect_name(parser); // Reports the error.
    }
    advance(parser);
    name.kind = TOKEN_IDENTIFIER;
    return name;
}

// --- Depth ---
// Two measures are needed. depth limits the parser's recursion:
// parentheses, nested blocks. height limits the height of the tree, because
// 1 + 1 + 1 + ... is read with a simple loop but gives a deep tree.

static void report_too_deep(Parser *parser, Token token) {
    if (!has_error(parser)) {
        SourcePosition position = {parser->diagnostics, token.line, token.column};
        diagnostic_report_too_deep(position, AST_MAX_DEPTH);
    }
    // Even if is_tolerant: continuing would allow a tree of any depth.
    if (parser->is_stopped) {
        parser->is_stopped = false;
        parser->current = parser->stopped_at;
    }
    skip_file(parser);
}

// To call before any recursive reading, with leave_level after. If
// the limit is exceeded, the current token becomes the end of the file, which stops everything.
static void enter_level(Parser *parser) {
    parser->depth++;
    if (parser->depth > AST_MAX_DEPTH) {
        report_too_deep(parser, parser->current);
    }
}

static void leave_level(Parser *parser) {
    parser->depth--;
}

static int max(int a, int b) {
    return a > b ? a : b;
}

static int max_height(int height, const Expression *child) {
    return child != NULL ? max(height, child->height) : height;
}

// To call when the children of an expression are in place.
static void update_height(Parser *parser, Expression *expression) {
    int height = max_height(0, expression->left);
    height = max_height(height, expression->right);
    for (const Expression *argument = expression->arguments; argument != NULL;
         argument = argument->next) {
        height = max_height(height, argument);
        height = max_height(height, argument->entry_key);
    }

    expression->height = height + 1;
    if (expression->height > parser->tallest) {
        parser->tallest = expression->height;
    }
    if (expression->height > AST_MAX_DEPTH) {
        report_too_deep(parser, expression->token);
    }
}

// --- Imported modules ---

static bool is_module(const Parser *parser, Token name) {
    for (const Import *import = parser->module->imports; import != NULL;
         import = import->next) {
        if (import->name.length == name.length &&
            memcmp(import->name.start, name.start, name.length) == 0) {
            return true;
        }
    }
    return false;
}

// Is the current token the point of player.create, where name is an imported module?
static bool is_module_access(const Parser *parser, Token name) {
    return check(parser, TOKEN_DOT) && is_module(parser, name);
}

// Name of a variable, function or type that the author declares. If it was also
// that of a module, player.x would be ambiguous.
static Token expect_new_name(Parser *parser) {
    Token name = expect_name(parser);
    if (is_module(parser, name)) {
        SourcePosition position = {parser->diagnostics, name.line, name.column};
        diagnostic_report_source(position, DIAG_NAME_OF_MODULE, token_text(name));
        stop_parsing(parser);
    }
    return name;
}

// --- After an error ---

// Can this token start a statement, or end a block?
static bool can_resume_block(TokenKind kind) {
    switch (kind) {
    case TOKEN_IDENTIFIER:
    case TOKEN_BREAK:
    case TOKEN_CONTINUE:
    case TOKEN_ELSE:
    case TOKEN_ELSEIF:
    case TOKEN_END:
    case TOKEN_ENUM:
    case TOKEN_EXPORT:
    case TOKEN_EXTERN:
    case TOKEN_FOR:
    case TOKEN_FUNCTION:
    case TOKEN_IF:
    case TOKEN_LOCAL:
    case TOKEN_MATCH:
    case TOKEN_PCALL:
    case TOKEN_RETURN:
    case TOKEN_TYPE:
    case TOKEN_WHILE:
        return true;
    default:
        return false;
    }
}

static bool can_resume_module(TokenKind kind) {
    return kind == TOKEN_EXPORT || kind == TOKEN_EXTERN || kind == TOKEN_FUNCTION ||
           kind == TOKEN_TYPE || kind == TOKEN_ENUM || kind == TOKEN_LOCAL ||
           kind == TOKEN_IMPORT;
}

// If the reading is stopped, continues at the first token of a line that can_resume accepts, or
// just after opener if it comes before: the then of an if, for example. start is where what
// failed begins: resuming there would fail again, without end.
static void resume(Parser *parser, bool (*can_resume)(TokenKind), TokenKind opener,
                   const char *start) {
    if (!parser->is_stopped) {
        return;
    }
    parser->is_stopped = false;
    int line = parser->previous.line;
    parser->current = parser->stopped_at;
    while (!check(parser, TOKEN_END_OF_FILE)) {
        bool is_opener = check(parser, opener);
        bool starts_line = parser->current.line > line && parser->current.start != start;
        if (!is_opener && starts_line && can_resume(parser->current.kind)) {
            return;
        }
        line = parser->current.line;
        advance(parser);
        if (is_opener) {
            return;
        }
    }
}

// Before the block of an if, a while or a for: its statements are read even after an error in
// the condition.
static void expect_opener(Parser *parser, TokenKind opener) {
    expect(parser, opener);
    resume(parser, can_resume_block, opener, NULL);
}

// Token after the current token, without consuming anything.
static TokenKind next_kind(const Parser *parser) {
    Lexer copy = parser->lexer;
    return lexer_next(&copy).kind;
}

// --- Types ---

static Type *parse_type(Parser *parser);

// "{" type "}" or "{" "[" type "]" ":" type "}"
static Type *parse_table_type(Parser *parser) {
    Token token = parser->current;
    expect(parser, TOKEN_LEFT_BRACE);
    Type *type;
    if (match(parser, TOKEN_LEFT_BRACKET)) {
        Type *key = parse_type(parser);
        expect(parser, TOKEN_RIGHT_BRACKET);
        expect(parser, TOKEN_COLON);
        type = types_new_dictionary(parser->types, key, parse_type(parser), token);
    } else {
        type = types_new_array(parser->types, parse_type(parser), token);
        if (check(parser, TOKEN_COLON)) { // {string: int}, without brackets.
            report_syntax_error(parser, DIAG_WRONG_ARRAY_TYPE);
        }
    }
    expect(parser, TOKEN_RIGHT_BRACE);
    return type;
}

// "(" [type {"," type}] ")" "->" (type | "(" ")")
// Without an arrow, the parentheses only group: ((int) -> int)? is a function or nil.
static Type *parse_function_type(Parser *parser) {
    Type *function = types_new_function(parser->types, parser->current);
    expect(parser, TOKEN_LEFT_PAREN);
    if (!check(parser, TOKEN_RIGHT_PAREN)) {
        do {
            types_add_parameter(function, parse_type(parser));
        } while (match(parser, TOKEN_COMMA));
    }
    expect(parser, TOKEN_RIGHT_PAREN);
    if (function->parameter_count == 1 && !check(parser, TOKEN_ARROW)) {
        return function->parameters[0];
    }
    expect(parser, TOKEN_ARROW);
    if (check(parser, TOKEN_LEFT_PAREN) && next_kind(parser) == TOKEN_RIGHT_PAREN) {
        advance(parser);
        advance(parser);
        types_set_result(function, NULL);
    } else {
        types_set_result(function, parse_type(parser));
    }
    return function;
}

static bool is_letter(Token token, char letter) {
    return token.length == 1 && token.start[0] == letter;
}

// Type designated by a name, already consumed.
static Type *parse_named_type(Parser *parser, Token name) {
    if (is_module_access(parser, name)) {
        advance(parser);
        return types_new_imported(parser->types, name, expect_name(parser));
    }
    if (parser->element != NULL && is_letter(name, 'T')) {
        return parser->element;
    }
    if (parser->key != NULL && is_letter(name, 'K')) {
        return parser->key;
    }
    return types_new_named(parser->types, name);
}

// type = ([NAME "."] NAME | table type | function type) ["?"]
static Type *parse_type(Parser *parser) {
    Token token = parser->current;
    Type *type;

    enter_level(parser);
    if (check(parser, TOKEN_LEFT_BRACE)) {
        type = parse_table_type(parser);
    } else if (check(parser, TOKEN_LEFT_PAREN)) {
        type = parse_function_type(parser);
    } else {
        if (!match(parser, TOKEN_IDENTIFIER)) {
            report_syntax_error(parser, DIAG_EXPECTED_TYPE);
        }
        type = parse_named_type(parser, token);
        // int[] and array<int> come from other languages.
        if (check(parser, TOKEN_LEFT_BRACKET) || check(parser, TOKEN_LESS)) {
            report_syntax_error(parser, DIAG_WRONG_ARRAY_TYPE);
        }
    }
    // Two ? are read but refused by the checker, whose message is clearer.
    for (int i = 0; i < 2 && match(parser, TOKEN_QUESTION); i++) {
        type = types_new_optional(parser->types, type, token);
    }
    leave_level(parser);
    return type;
}

// --- Expressions ---

static Expression *parse_expression(Parser *parser);
static Expression *parse_lambda(Parser *parser, Token name);

// The larger the number, the higher the operator's priority. 0: this token
// is not a binary operator. not, # and the unary minus come before all
// of these: see parse_unary.
static int binary_precedence(TokenKind kind) {
    switch (kind) {
    case TOKEN_OR:
        return 1;
    case TOKEN_AND:
        return 2;
    case TOKEN_EQUAL_EQUAL:
    case TOKEN_NOT_EQUAL:
    case TOKEN_LESS:
    case TOKEN_LESS_EQUAL:
    case TOKEN_GREATER:
    case TOKEN_GREATER_EQUAL:
        return 3;
    case TOKEN_DOT_DOT:
        return 4;
    case TOKEN_PLUS:
    case TOKEN_MINUS:
        return 5;
    case TOKEN_STAR:
    case TOKEN_SLASH:
    case TOKEN_SLASH_SLASH:
    case TOKEN_PERCENT:
        return 6;
    default:
        return 0;
    }
}

// value = [NAME "=" | "[" expression "]" "="] expression
static Expression *parse_table_entry(Parser *parser) {
    Token name = {0};
    Expression *key = NULL;
    if (match(parser, TOKEN_LEFT_BRACKET)) {
        key = parse_expression(parser);
        expect(parser, TOKEN_RIGHT_BRACKET);
        expect(parser, TOKEN_ASSIGN);
    } else if (can_name_field(parser->current.kind) && next_kind(parser) == TOKEN_ASSIGN) {
        name = expect_field_name(parser);
        advance(parser);
    }
    Expression *value = parse_expression(parser);
    value->entry_name = name;
    value->entry_key = key;
    return value;
}

// table = "{" [value {"," value} [","]] "}"
static Expression *parse_table(Parser *parser) {
    Expression *table = ast_new_expression(EXPRESSION_TABLE, parser->current);
    Expression **slot = &table->arguments; // Same principle as in parse_block.
    expect(parser, TOKEN_LEFT_BRACE);

    while (!check(parser, TOKEN_RIGHT_BRACE)) {
        *slot = parse_table_entry(parser);
        slot = &(*slot)->next;
        if (!match(parser, TOKEN_COMMA)) {
            break;
        }
    }
    update_height(parser, table);
    expect(parser, TOKEN_RIGHT_BRACE);
    return table;
}

// expression {"," expression} ")"
// Adds them to the end of the list of call, where slot designates the next free slot.
static void parse_argument_list(Parser *parser, Expression *call, Expression **slot) {
    do {
        *slot = parse_expression(parser);
        slot = &(*slot)->next;
    } while (match(parser, TOKEN_COMMA));
    update_height(parser, call);
    expect(parser, TOKEN_RIGHT_PAREN);
}

// arguments = "(" [expression {"," expression}] ")"
static void parse_arguments(Parser *parser, Expression *call, Expression **slot) {
    expect(parser, TOKEN_LEFT_PAREN);
    if (match(parser, TOKEN_RIGHT_PAREN)) {
        update_height(parser, call);
    } else {
        parse_argument_list(parser, call, slot);
    }
}

// "." NAME. The dot is already consumed.
static Expression *parse_field_access(Parser *parser, Expression *owner) {
    Expression *access = ast_new_expression(EXPRESSION_FIELD, expect_field_name(parser));
    access->left = owner;
    return access;
}

// "[" expression "]". The opening bracket is already consumed.
static Expression *parse_index_access(Parser *parser, Expression *owner) {
    Expression *access = ast_new_expression(EXPRESSION_INDEX, parser->previous);
    access->left = owner;
    access->right = parse_expression(parser);
    expect(parser, TOKEN_RIGHT_BRACKET);
    return access;
}

// ":" NAME arguments. The colon is already consumed.
static Expression *parse_method_call(Parser *parser, Expression *receiver) {
    Expression *call = ast_new_expression(EXPRESSION_METHOD_CALL, expect_name(parser));
    call->arguments = receiver;
    parse_arguments(parser, call, &receiver->next);
    return call;
}

// Call of a function held by an expression: p.on_hit(5), handlers[1](5) or f(1)(2).
static Expression *parse_value_call(Parser *parser, Expression *callee) {
    Expression *call = ast_new_expression(EXPRESSION_CALL, callee->token);
    call->left = callee;
    parse_arguments(parser, call, &call->arguments);
    return call;
}

// access = start {"." NAME | "[" expression "]" | ":" NAME arguments | arguments}
static Expression *parse_accesses(Parser *parser, Expression *start) {
    while (true) {
        if (match(parser, TOKEN_DOT)) {
            start = parse_field_access(parser, start);
        } else if (match(parser, TOKEN_LEFT_BRACKET)) {
            start = parse_index_access(parser, start);
        } else if (match(parser, TOKEN_COLON)) {
            start = parse_method_call(parser, start);
        } else if (check(parser, TOKEN_LEFT_PAREN)) {
            start = parse_value_call(parser, start);
        } else {
            return start;
        }
        update_height(parser, start);
    }
}

// "abc":upper(), without parentheses around the text. A dot is only read to say that a colon is
// needed. Nothing else can follow a text: { "a": 1 }, for example, stays a wrong table.
static Expression *parse_text_accesses(Parser *parser, Expression *text) {
    bool is_access = (check(parser, TOKEN_COLON) || check(parser, TOKEN_DOT)) &&
                     next_kind(parser) == TOKEN_IDENTIFIER;
    return is_access ? parse_accesses(parser, text) : text;
}

// name = [NAME "."] NAME [arguments] with its accesses
// Before the dot, only an imported module: for the others, the dot is an access.
static Expression *parse_name(Parser *parser) {
    Token name = parser->current;
    Token module = {0};
    advance(parser);
    if (is_module_access(parser, name)) {
        module = name;
        advance(parser);
        name = expect_name(parser);
    }
    bool is_call = check(parser, TOKEN_LEFT_PAREN);
    Expression *start =
        ast_new_expression(is_call ? EXPRESSION_CALL : EXPRESSION_VARIABLE, name);
    start->module = module;
    if (is_call) {
        parse_arguments(parser, start, &start->arguments);
    }
    return parse_accesses(parser, start);
}

// The value of a text, after its {. Leaves the lexer just after the }.
static Expression *parse_text_value(Parser *parser) {
    advance(parser);
    if (check(parser, TOKEN_RIGHT_BRACE)) {
        report_syntax_error(parser, DIAG_EMPTY_VALUE);
    }
    Expression *value = parse_expression(parser);
    if (!check(parser, TOKEN_RIGHT_BRACE)) {
        expect(parser, TOKEN_RIGHT_BRACE); // Reports the error.
    }
    return value;
}

// text = "`" {characters | "{" expression "}"} "`"
// The lexer gives the text as a single token: we go back to its start to read its pieces.
static Expression *parse_text(Parser *parser) {
    Token token = parser->current;
    Lexer after = parser->lexer;
    Expression *text = ast_new_expression(EXPRESSION_TEXT, token);
    Expression **slot = &text->arguments; // Same principle as in parse_block.

    parser->lexer.current = token.start;
    parser->lexer.line = token.line;
    parser->lexer.column = token.column;
    parser->after_text = &after;
    while (true) {
        Token piece = lexer_next_piece(&parser->lexer);
        if (piece.length > 2) { // More than its two delimiters.
            *slot = ast_new_expression(EXPRESSION_STRING, piece);
            slot = &(*slot)->next;
        }
        if (piece.start[piece.length - 1] == '`') {
            break;
        }
        *slot = parse_text_value(parser);
        if (parser->after_text == NULL) {
            return text; // After an error: see leave_text.
        }
        slot = &(*slot)->next;
        parser->lexer.current = parser->current.start; // Back on the }.
        parser->lexer.column = parser->current.column;
    }
    parser->after_text = NULL;
    parser->lexer = after;
    advance(parser);
    update_height(parser, text);
    return text;
}

// primary = INTEGER | FLOAT | "true" | "false" | "nil" | table | name | lambda
//         | (STRING | text) [":" NAME arguments with its accesses]
//         | "(" expression ")" with its accesses
// On error, gives EXPRESSION_MISSING.
static Expression *parse_primary(Parser *parser) {
    Token token = parser->current;

    switch (token.kind) {
    case TOKEN_INTEGER:
        advance(parser);
        return ast_new_expression(EXPRESSION_INTEGER, token);
    case TOKEN_FLOAT:
        advance(parser);
        return ast_new_expression(EXPRESSION_FLOAT, token);
    case TOKEN_STRING:
        advance(parser);
        return parse_text_accesses(parser, ast_new_expression(EXPRESSION_STRING, token));
    case TOKEN_TEXT:
        return parse_text_accesses(parser, parse_text(parser));
    case TOKEN_TRUE:
    case TOKEN_FALSE:
        advance(parser);
        return ast_new_expression(EXPRESSION_BOOLEAN, token);
    case TOKEN_NIL:
        advance(parser);
        return ast_new_expression(EXPRESSION_NIL, token);
    case TOKEN_IDENTIFIER:
        return parse_name(parser);
    case TOKEN_TYPE: { // type(x): the only keyword that is also a function, as in Luau.
        advance(parser);
        Expression *call = ast_new_expression(EXPRESSION_CALL, token);
        parse_arguments(parser, call, &call->arguments);
        return parse_accesses(parser, call);
    }
    case TOKEN_LEFT_BRACE:
        return parse_table(parser);
    case TOKEN_LEFT_PAREN: {
        advance(parser);
        // No node for the parentheses: the shape of the tree is enough.
        Expression *inside = parse_expression(parser);
        expect(parser, TOKEN_RIGHT_PAREN);
        return parse_accesses(parser, inside);
    }
    case TOKEN_FUNCTION:
        advance(parser);
        return parse_lambda(parser, token);
    case TOKEN_PCALL:
        report_syntax_error(parser, DIAG_PCALL_IN_EXPRESSION);
        return ast_new_expression(EXPRESSION_MISSING, token);
    default:
        report_syntax_error(parser, DIAG_EXPECTED_EXPRESSION);
        return ast_new_expression(EXPRESSION_MISSING, token);
    }
}

// unary = ("not" | "-" | "#") unary | primary
static Expression *parse_unary(Parser *parser) {
    Expression *expression;

    // Every nested expression goes through here: a single check is enough.
    enter_level(parser);
    Token operator = parser->current;
    if (match(parser, TOKEN_NOT) || match(parser, TOKEN_MINUS) ||
        match(parser, TOKEN_HASH)) {
        expression = ast_new_expression(EXPRESSION_UNARY, operator);
        expression->right = parse_unary(parser);
        update_height(parser, expression);
    } else {
        expression = parse_primary(parser);
    }
    leave_level(parser);
    return expression;
}

// Reads a sequence of operations whose priority is at least minimum.
//
// Example with 1 + 2 * 3: after "1 +", the right side is read with a
// minimum greater than the priority of +. It therefore takes "2 * 3" entirely.
// With 1 - 2 - 3, it stops at 2, which correctly gives (1 - 2) - 3.
static Expression *parse_binary(Parser *parser, int minimum) {
    Expression *left = parse_unary(parser);

    while (binary_precedence(parser->current.kind) >= minimum) {
        Token operator = parser->current;
        advance(parser);

        Expression *binary = ast_new_expression(EXPRESSION_BINARY, operator);
        binary->left = left;
        binary->right = parse_binary(parser, binary_precedence(operator.kind) + 1);
        update_height(parser, binary);
        left = binary;
    }
    return left;
}

static Expression *parse_expression(Parser *parser) {
    return parse_binary(parser, 1);
}

// --- Statements ---

static Statement *parse_block(Parser *parser);

// The call that pcall protects, from what designates its function.
static Expression *protected_call(Expression *callee) {
    if (callee->kind == EXPRESSION_VARIABLE) { // The name of a function, or a variable.
        callee->kind = EXPRESSION_CALL;
        return callee;
    }
    Expression *call = ast_new_expression(EXPRESSION_CALL, callee->token);
    call->left = callee;
    return call;
}

// pcall = "pcall" "(" expression {"," expression} ")"
// The tree contains the protected call, as if it were written f(x).
static Statement *parse_pcall(Parser *parser) {
    Statement *statement = ast_new_statement(STATEMENT_PCALL, parser->current);
    expect(parser, TOKEN_PCALL);
    expect(parser, TOKEN_LEFT_PAREN);
    Expression *callee = parse_expression(parser);
    bool is_called = callee->kind == EXPRESSION_CALL || callee->kind == EXPRESSION_METHOD_CALL;
    if (is_called && check(parser, TOKEN_RIGHT_PAREN)) { // pcall(f(x))
        report_syntax_error(parser, DIAG_PCALL_ARGUMENTS);
    }
    Expression *call = protected_call(callee);
    statement->value = call;
    if (match(parser, TOKEN_COMMA)) {
        parse_argument_list(parser, call, &call->arguments);
    } else if (!match(parser, TOKEN_RIGHT_PAREN)) {
        report_syntax_error(parser, DIAG_PCALL_ARGUMENTS);
    }
    return statement;
}

// Rest of "local ok", when the current token is a comma or when pcall follows the = sign.
// names = {"," NAME} "=" pcall
static Statement *parse_local_pcall(Parser *parser, Token first) {
    Token names[3] = {first};
    int count = 1;
    while (count < 3 && match(parser, TOKEN_COMMA)) {
        names[count] = expect_new_name(parser);
        count++;
    }
    expect(parser, TOKEN_ASSIGN);
    if (!check(parser, TOKEN_PCALL)) {
        report_syntax_error(parser, DIAG_SEVERAL_VARIABLES);
    }
    Statement *statement = parse_pcall(parser);
    statement->variable.name = names[0];
    statement->pcall_result.name = names[1];
    statement->pcall_message.name = names[2];
    return statement;
}

// local = "local" NAME [":" TYPE] "=" expression
//       | "local" "function" NAME signature block "end"
//       | "local" NAME names
static Statement *parse_local(Parser *parser) {
    expect(parser, TOKEN_LOCAL);
    if (match(parser, TOKEN_FUNCTION)) {
        Statement *function = ast_new_statement(STATEMENT_LOCAL, expect_new_name(parser));
        function->value = parse_lambda(parser, function->token);
        return function;
    }
    Token name = expect_new_name(parser);
    if (check(parser, TOKEN_COMMA) ||
        (check(parser, TOKEN_ASSIGN) && next_kind(parser) == TOKEN_PCALL)) {
        return parse_local_pcall(parser, name);
    }
    Statement *statement = ast_new_statement(STATEMENT_LOCAL, name);

    if (match(parser, TOKEN_COLON)) {
        statement->type = parse_type(parser);
    }
    expect(parser, TOKEN_ASSIGN);
    statement->value = parse_expression(parser);
    return statement;
}

// if = "if" expression "then" block {"elseif" expression "then" block}
//      ["else" block] "end"
// Also called on each elseif. opener stays the starting if, because a single
// end closes the whole chain.
static Statement *parse_if(Parser *parser, Token opener) {
    Statement *statement = ast_new_statement(STATEMENT_IF, parser->current);
    advance(parser);
    statement->value = parse_expression(parser);
    expect_opener(parser, TOKEN_THEN);
    statement->body = parse_block(parser);

    if (check(parser, TOKEN_ELSEIF)) {
        enter_level(parser);
        statement->else_body = parse_if(parser, opener);
        leave_level(parser);
        return statement;
    }
    if (match(parser, TOKEN_ELSE)) {
        statement->else_body = parse_block(parser);
    }
    expect_end(parser, opener);
    return statement;
}

// while = "while" expression "do" block "end"
static Statement *parse_while(Parser *parser) {
    Token opener = parser->current;
    Statement *statement = ast_new_statement(STATEMENT_WHILE, opener);
    advance(parser);
    statement->value = parse_expression(parser);
    expect_opener(parser, TOKEN_DO);
    statement->body = parse_block(parser);
    expect_end(parser, opener);
    return statement;
}

static bool is_iterator(Token name) {
    return name.kind == TOKEN_IDENTIFIER &&
           ((name.length == strlen("pairs") && memcmp(name.start, "pairs", name.length) == 0) ||
            (name.length == strlen("ipairs") && memcmp(name.start, "ipairs", name.length) == 0));
}

// Rest of "for first".
// for_each = "for" NAME ["," NAME] "in" ("pairs" | "ipairs") "(" expression ")" "do" block "end"
static Statement *parse_for_each(Parser *parser, Token opener, Token first) {
    Token second = {0};
    if (match(parser, TOKEN_COMMA)) {
        second = expect_new_name(parser);
    }
    expect(parser, TOKEN_IN);
    Statement *statement = ast_new_statement(STATEMENT_FOR_EACH, parser->current);
    statement->variable.name = first;
    statement->element.name = second;
    if (!is_iterator(parser->current)) {
        report_syntax_error(parser, DIAG_FOR_IN);
    }
    advance(parser);
    expect(parser, TOKEN_LEFT_PAREN);
    statement->value = parse_expression(parser);
    expect(parser, TOKEN_RIGHT_PAREN);
    expect_opener(parser, TOKEN_DO);
    statement->body = parse_block(parser);
    expect_end(parser, opener);
    return statement;
}

// for = "for" NAME "=" expression "," expression ["," expression] "do" block "end"
static Statement *parse_for(Parser *parser) {
    Token opener = parser->current;
    advance(parser);
    Token name = expect_new_name(parser);
    if (check(parser, TOKEN_COMMA) || check(parser, TOKEN_IN)) {
        return parse_for_each(parser, opener, name);
    }
    Statement *statement = ast_new_statement(STATEMENT_FOR, name);

    if (!match(parser, TOKEN_ASSIGN)) {
        report_syntax_error(parser, DIAG_FOR_IN);
    }
    statement->value = parse_expression(parser);
    expect(parser, TOKEN_COMMA);
    statement->limit = parse_expression(parser);
    if (match(parser, TOKEN_COMMA)) {
        statement->step = parse_expression(parser);
    }
    expect_opener(parser, TOKEN_DO);
    statement->body = parse_block(parser);
    expect_end(parser, opener);
    return statement;
}

static bool is_word(Token token, const char *word) {
    return token.kind == TOKEN_IDENTIFIER && token.length == strlen(word) &&
           memcmp(token.start, word, token.length) == 0;
}

// Is the current token the "case" of a match? It is not a keyword: a variable can have this name.
// But only a case is two names in a row. Three in a row are a variable, then a case:
// "return case" before "case Circle".
static bool is_at_case(const Parser *parser) {
    if (parser->match_depth == 0 || !is_word(parser->current, "case")) {
        return false;
    }
    Lexer copy = parser->lexer;
    Token name = lexer_next(&copy);
    return name.kind == TOKEN_IDENTIFIER &&
           (!is_word(name, "case") || lexer_next(&copy).kind != TOKEN_IDENTIFIER);
}

// function, type, enum, extern and export are never allowed in a block: if one is seen, the
// end of the previous function was forgotten.
static bool is_at_block_end(const Parser *parser) {
    return check(parser, TOKEN_END) || check(parser, TOKEN_ELSE) ||
           check(parser, TOKEN_ELSEIF) || check(parser, TOKEN_FUNCTION) ||
           check(parser, TOKEN_TYPE) || check(parser, TOKEN_EXTERN) ||
           check(parser, TOKEN_EXPORT) || check(parser, TOKEN_ENUM) ||
           check(parser, TOKEN_END_OF_FILE) || is_at_case(parser);
}

// case = "case" NAME ["(" NAME {"," NAME} ")"] "then" block
static Statement *parse_case(Parser *parser) {
    advance(parser);
    Token name = expect_name(parser);
    Statement *statement = ast_new_statement(STATEMENT_CASE, name);
    statement->value = ast_new_expression(EXPRESSION_CASE, name);
    if (check(parser, TOKEN_DOT)) { // case Shape.Circle
        report_syntax_error(parser, DIAG_QUALIFIED_CASE);
    }
    if (match(parser, TOKEN_LEFT_PAREN)) {
        Parameter **slot = &statement->parameters; // Same principle as in parse_block.
        do {
            *slot = ast_new_parameter(expect_new_name(parser), NULL);
            slot = &(*slot)->next;
        } while (match(parser, TOKEN_COMMA));
        expect(parser, TOKEN_RIGHT_PAREN);
    }
    expect_opener(parser, TOKEN_THEN);
    statement->body = parse_block(parser);
    return statement;
}

// match = "match" expression case {case} ["else" block] "end"
static Statement *parse_match(Parser *parser) {
    Token opener = parser->current;
    Statement *statement = ast_new_statement(STATEMENT_MATCH, opener);
    advance(parser);
    statement->value = parse_expression(parser);
    resume(parser, can_resume_block, TOKEN_END_OF_FILE, NULL);

    parser->match_depth++;
    // No statement can come first: here, "case" is always the start of a case.
    bool has_case = is_word(parser->current, "case");
    if (!has_case) {
        report_syntax_error(parser, DIAG_EXPECTED_CASE);
    }
    Statement **slot = &statement->body;
    for (; has_case; has_case = is_at_case(parser)) {
        *slot = parse_case(parser);
        slot = &(*slot)->next;
    }
    if (check(parser, TOKEN_ELSE)) {
        statement->else_token = parser->current;
        advance(parser);
        statement->else_body = parse_block(parser);
    }
    parser->match_depth--;
    expect_end(parser, opener);
    return statement;
}

// return = "return" [expression]
// Always last in its block, as in Lua. Otherwise, we would not know whether
// what follows a lone return is its value or another statement.
static Statement *parse_return(Parser *parser) {
    Statement *statement = ast_new_statement(STATEMENT_RETURN, parser->current);
    advance(parser);

    // Without a parenthesis, it is the next function: the end of this one was forgotten.
    bool returns_function =
        check(parser, TOKEN_FUNCTION) && next_kind(parser) == TOKEN_LEFT_PAREN;
    if (!is_at_block_end(parser) || returns_function) {
        statement->value = parse_expression(parser);
    }
    if (!is_at_block_end(parser)) {
        report_syntax_error(parser, DIAG_RETURN_NOT_LAST);
    }
    return statement;
}

// break = "break", and continue = "continue"
// Always last in its block, like return: what would follow would
// never be executed.
static Statement *parse_jump(Parser *parser, StatementKind kind, DiagnosticKind error) {
    Statement *statement = ast_new_statement(kind, parser->current);
    advance(parser);
    if (!is_at_block_end(parser)) {
        report_syntax_error(parser, error);
    }
    return statement;
}

static bool is_concatenation(const Expression *expression) {
    return expression != NULL && expression->kind == EXPRESSION_BINARY &&
           expression->token.kind == TOKEN_DOT_DOT;
}

// The operation hidden in +=, or TOKEN_ERROR if kind is another token.
static TokenKind updating_operation(TokenKind kind) {
    switch (kind) {
    case TOKEN_PLUS_ASSIGN:    return TOKEN_PLUS;
    case TOKEN_MINUS_ASSIGN:   return TOKEN_MINUS;
    case TOKEN_STAR_ASSIGN:    return TOKEN_STAR;
    case TOKEN_DOT_DOT_ASSIGN: return TOKEN_DOT_DOT;
    default:                   return TOKEN_ERROR;
    }
}

// Rest of x += v, whose operator is already consumed: gives x + v. For t[i] += v, t and i
// must be computed only once: a node stands for the old value of t[i].
static Expression *parse_update(Parser *parser, const Expression *place) {
    Token operator = parser->previous;
    operator.kind = updating_operation(operator.kind);
    operator.length--; // Without the =.
    bool is_variable = place->kind == EXPRESSION_VARIABLE;
    Expression *old = ast_new_expression(
        is_variable ? EXPRESSION_VARIABLE : EXPRESSION_OLD_VALUE, place->token);
    old->place = place;

    // s ..= a .. b gives (s .. a) .. b, the same tree as s = s .. a .. b.
    Expression *value = parse_expression(parser);
    Expression **first = &value;
    while (operator.kind == TOKEN_DOT_DOT && is_concatenation(*first)) {
        (*first)->height++;
        first = &(*first)->left;
    }
    Expression *update = ast_new_expression(EXPRESSION_BINARY, operator);
    update->left = old;
    update->right = *first;
    update_height(parser, update);
    *first = update;
    return value;
}

// assignment = NAME {access} ("=" | "+=" | "-=" | "*=" | "..=") expression
// A call can also serve as a statement.
static Statement *parse_assign_or_call(Parser *parser) {
    Token name = parser->current;
    Expression *place = parse_name(parser);

    if (place->kind == EXPRESSION_CALL || place->kind == EXPRESSION_METHOD_CALL) {
        Statement *call = ast_new_statement(STATEMENT_CALL, name);
        call->value = place;
        return call;
    }

    Statement *assign = ast_new_statement(STATEMENT_ASSIGN, name);
    assign->place = place;
    assign->operator = parser->current;
    if (match(parser, TOKEN_ASSIGN)) {
        assign->value = parse_expression(parser);
    } else if (updating_operation(assign->operator.kind) != TOKEN_ERROR) {
        advance(parser);
        assign->value = parse_update(parser, place);
    } else {
        report_syntax_error(parser, DIAG_EXPECTED_ASSIGN_OR_CALL);
        assign->value = ast_new_expression(EXPRESSION_MISSING, parser->current);
    }
    return assign;
}

// Returns NULL on error.
static Statement *parse_statement(Parser *parser) {
    switch (parser->current.kind) {
    case TOKEN_LOCAL:
        return parse_local(parser);
    case TOKEN_PCALL:
        return parse_pcall(parser);
    case TOKEN_IF:
        return parse_if(parser, parser->current);
    case TOKEN_WHILE:
        return parse_while(parser);
    case TOKEN_FOR:
        return parse_for(parser);
    case TOKEN_MATCH:
        return parse_match(parser);
    case TOKEN_BREAK:
        return parse_jump(parser, STATEMENT_BREAK, DIAG_BREAK_NOT_LAST);
    case TOKEN_CONTINUE:
        return parse_jump(parser, STATEMENT_CONTINUE, DIAG_CONTINUE_NOT_LAST);
    case TOKEN_RETURN:
        return parse_return(parser);
    case TOKEN_IDENTIFIER:
        return parse_assign_or_call(parser);
    case TOKEN_REQUIRES:
    case TOKEN_ENSURES:
        report_syntax_error(parser, DIAG_MISPLACED_CONTRACT);
        return NULL;
    default:
        report_syntax_error(parser, DIAG_EXPECTED_STATEMENT);
        return NULL;
    }
}

// block = {statement}
// Does not consume the keyword that ends the block. Returns NULL if it is empty.
static Statement *parse_block(Parser *parser) {
    Statement *first = NULL;
    // Designates the slot where to store the next statement: first at first,
    // then the next of the last statement added.
    Statement **slot = &first;

    while (!is_at_block_end(parser)) {
        // Every nested block goes through here: a single check is enough.
        const char *start = parser->current.start;
        enter_level(parser);
        Statement *statement = parse_statement(parser);
        leave_level(parser);
        if (statement != NULL) {
            *slot = statement;
            slot = &statement->next;
        }
        resume(parser, can_resume_block, TOKEN_END_OF_FILE, start);
    }
    return first;
}

// --- Declarations ---

// field = ["weak"] NAME ":" type
static Field *parse_field(Parser *parser) {
    bool is_weak = next_kind(parser) != TOKEN_COLON && match(parser, TOKEN_WEAK);
    Token name = expect_field_name(parser);
    expect(parser, TOKEN_COLON);
    Field *field = ast_new_field(name, parse_type(parser));
    field->is_weak = is_weak;
    return field;
}

bool parser_is_alias(Lexer lexer) {
    if (lexer_next(&lexer).kind != TOKEN_LEFT_BRACE) {
        return true;
    }
    switch (lexer_next(&lexer).kind) {
    case TOKEN_LEFT_BRACE:
    case TOKEN_LEFT_BRACKET:
    case TOKEN_LEFT_PAREN:
        return true; // {{int}}, {[string]: int}, {(int) -> int}
    case TOKEN_IDENTIFIER: {
        TokenKind after = lexer_next(&lexer).kind; // {string}, {player.Player}
        return after == TOKEN_RIGHT_BRACE || after == TOKEN_DOT || after == TOKEN_QUESTION;
    }
    default:
        return false;
    }
}

// type declaration = "type" NAME "=" ("{" field {"," field} [","] "}" | type)
static Structure *parse_structure(Parser *parser) {
    expect(parser, TOKEN_TYPE);
    Structure *structure = ast_new_structure(expect_new_name(parser));
    Field **slot = &structure->fields; // Same principle as in parse_block.
    unsigned index = 0;

    expect(parser, TOKEN_ASSIGN);
    const char *end = parser->module->source + parser->module->length;
    if (parser_is_alias(lexer_create(parser->current.start,
                                     (size_t)(end - parser->current.start)))) {
        structure->alias = parse_type(parser);
        return structure;
    }
    expect(parser, TOKEN_LEFT_BRACE);
    do {
        *slot = parse_field(parser);
        (*slot)->index = index++;
        slot = &(*slot)->next;
    } while (match(parser, TOKEN_COMMA) && !check(parser, TOKEN_RIGHT_BRACE));
    expect(parser, TOKEN_RIGHT_BRACE);
    return structure;
}

// enum case = NAME ["(" NAME ":" type {"," NAME ":" type} ")"]
static Structure *parse_enum_case(Parser *parser) {
    Structure *choice = ast_new_structure(expect_name(parser));
    if (!match(parser, TOKEN_LEFT_PAREN)) {
        return choice;
    }
    Field **slot = &choice->fields; // Same principle as in parse_block.
    unsigned index = 0;
    do {
        Token name = expect_field_name(parser);
        expect(parser, TOKEN_COLON);
        *slot = ast_new_field(name, parse_type(parser));
        (*slot)->index = index++;
        slot = &(*slot)->next;
    } while (match(parser, TOKEN_COMMA));
    expect(parser, TOKEN_RIGHT_PAREN);
    return choice;
}

// enum declaration = "enum" NAME "=" "{" enum case {"," enum case} [","] "}"
static Structure *parse_enum(Parser *parser) {
    expect(parser, TOKEN_ENUM);
    Structure *enumeration = ast_new_structure(expect_new_name(parser));
    Structure **slot = &enumeration->cases; // Same principle as in parse_block.
    unsigned index = 0;

    expect(parser, TOKEN_ASSIGN);
    expect(parser, TOKEN_LEFT_BRACE);
    do {
        *slot = parse_enum_case(parser);
        (*slot)->enumeration = enumeration;
        (*slot)->index = index++;
        slot = &(*slot)->next;
    } while (match(parser, TOKEN_COMMA) && !check(parser, TOKEN_RIGHT_BRACE));
    expect(parser, TOKEN_RIGHT_BRACE);
    return enumeration;
}

// parameters = "(" [NAME ":" TYPE {"," NAME ":" TYPE}] ")"
// If can_guess, a type can be missing: the checker will look for it.
static Parameter *parse_parameters(Parser *parser, bool can_guess) {
    Parameter *first = NULL;
    Parameter **slot = &first; // Same principle as in parse_block.

    expect(parser, TOKEN_LEFT_PAREN);
    if (match(parser, TOKEN_RIGHT_PAREN)) {
        return NULL;
    }
    do {
        Token name = expect_new_name(parser);
        bool has_type = match(parser, TOKEN_COLON);
        if (!has_type && !can_guess) {
            report_syntax_error(parser, DIAG_PARAMETER_WITHOUT_TYPE);
        }
        *slot = ast_new_parameter(name, has_type || !can_guess ? parse_type(parser) : NULL);
        slot = &(*slot)->next;
    } while (match(parser, TOKEN_COMMA));

    expect(parser, TOKEN_RIGHT_PAREN);
    return first;
}

// signature = parameters [":" type]
static void parse_signature(Parser *parser, Function *function, bool can_guess) {
    function->parameters = parse_parameters(parser, can_guess);
    if (match(parser, TOKEN_COLON)) {
        function->return_type = parse_type(parser);
    }
}

// extern function = "extern" STRING "function" NAME signature
static Function *parse_extern(Parser *parser) {
    expect(parser, TOKEN_EXTERN);
    Token library = parser->current;
    if (!match(parser, TOKEN_STRING)) {
        report_syntax_error(parser, DIAG_EXPECTED_LIBRARY);
        library = (Token){0}; // The function remains, like an ordinary one.
    }
    expect(parser, TOKEN_FUNCTION);
    Function *function = ast_new_function(expect_new_name(parser));
    function->library = library;
    parse_signature(parser, function, false);
    return function;
}

// contracts = {("requires" | "ensures") expression}
static Contract *parse_contracts(Parser *parser) {
    Contract *first = NULL;
    Contract **slot = &first; // Same principle as in parse_block.
    while (check(parser, TOKEN_REQUIRES) || check(parser, TOKEN_ENSURES)) {
        Contract *contract = ast_new_contract(parser->current);
        *slot = contract;
        slot = &contract->next;
        advance(parser);
        contract->start = parser->current;
        contract->condition = parse_expression(parser);
        const char *end = parser->previous.start + parser->previous.length;
        contract->text = (SourceText){contract->start.start,
                                      (size_t)(end - contract->start.start)};
    }
    return first;
}

// {T} or {[K]: T}, in a file provided by Azur.
static bool is_generic_receiver(const Parser *parser, const Type *receiver) {
    return parser->module->is_library && receiver != NULL && receiver->element != NULL &&
           receiver->element->kind == TYPE_NAMED && is_letter(receiver->element->token, 'T');
}

// function = "function" [type "."] NAME signature contracts block "end"
static Function *parse_function(Parser *parser) {
    Token opener = parser->current;
    expect(parser, TOKEN_FUNCTION);
    Type *receiver = NULL;
    if (check(parser, TOKEN_LEFT_BRACE) || next_kind(parser) == TOKEN_DOT) {
        receiver = parse_type(parser);
        expect(parser, TOKEN_DOT);
    }
    Function *function = ast_new_function(expect_new_name(parser));
    function->receiver = receiver;
    function->is_generic = is_generic_receiver(parser, receiver);
    function->start = opener;
    parser->has_lambda = false;
    parse_signature(parser, function, false);
    function->contracts = parse_contracts(parser);
    resume(parser, can_resume_block, TOKEN_END_OF_FILE, NULL);
    function->body = parse_block(parser);
    function->has_lambda = parser->has_lambda;
    expect_end(parser, opener);
    return function;
}

// lambda = "function" signature block "end"
// function is already consumed. name is that keyword, or the name of a local function.
static Expression *parse_lambda(Parser *parser, Token name) {
    Token opener = {.kind = TOKEN_FUNCTION, .line = name.line};
    Expression *expression = ast_new_expression(EXPRESSION_FUNCTION, name);
    Function *lambda = ast_new_function(name);
    expression->lambda = lambda;
    lambda->module = parser->module;

    // The body counts in the height: otherwise functions inside expressions inside functions
    // could give a tree of any depth.
    int outer_tallest = parser->tallest;
    parser->tallest = 0;
    parse_signature(parser, lambda, true);
    resume(parser, can_resume_block, TOKEN_END_OF_FILE, NULL);
    lambda->body = parse_block(parser);
    expect_end(parser, opener);
    expression->height = parser->tallest + 1;
    parser->tallest = max(outer_tallest, expression->height);
    if (expression->height > AST_MAX_DEPTH) {
        report_too_deep(parser, name);
    }
    lambda->has_lambda = true; // It can itself be the outermost, in a file local.
    parser->has_lambda = true;
    return expression;
}

// import = "import" STRING "as" NAME
static Import *parse_import(Parser *parser) {
    expect(parser, TOKEN_IMPORT);
    Token path = parser->current;
    if (!match(parser, TOKEN_STRING)) {
        report_syntax_error(parser, DIAG_EXPECTED_PATH);
    }
    expect(parser, TOKEN_AS);
    return ast_new_import(path, expect_name(parser));
}

Function *parser_parse_instance(Diagnostics *diagnostics, const Function *generic,
                                Type *element, Type *key, TypeList *types) {
    const Module *module = generic->module;
    size_t offset = (size_t)(generic->start.start - module->source);
    Parser parser = {.diagnostics = diagnostics,
                     .lexer = lexer_create(generic->start.start, module->length - offset),
                     .types = types,
                     .module = generic->module,
                     .element = element,
                     .key = key};
    parser.lexer.line = generic->start.line;
    parser.lexer.column = generic->start.column;
    parser.current = next_valid_token(&parser);
    Function *instance = parse_function(&parser);
    instance->module = generic->module;
    instance->is_exported = generic->is_exported;
    return instance;
}

// An import, a function, a type... of the whole file.
static void resume_module(Parser *parser, const char *start) {
    resume(parser, can_resume_module, TOKEN_END_OF_FILE, start);
}

// module = {import} {["export"] function | ["export"] extern function
//          | ["export"] type declaration | ["export"] enum declaration | local}
bool parser_parse(Diagnostics *diagnostics, Module *module, TypeList *types,
                  bool is_tolerant) {
    Parser parser = {.diagnostics = diagnostics,
                     .lexer = lexer_create(module->source, module->length),
                     .types = types,
                     .module = module,
                     .is_tolerant = is_tolerant};
    parser.current = next_valid_token(&parser);

    // Same principle as in parse_block.
    Function **function = &module->functions;
    Structure **structure = &module->structures;
    Statement **global = &module->globals;
    Import **import = &module->imports;
    while (check(&parser, TOKEN_IMPORT)) {
        const char *start = parser.current.start;
        *import = parse_import(&parser);
        import = &(*import)->next;
        resume_module(&parser, start);
    }
    while (!check(&parser, TOKEN_END_OF_FILE)) {
        const char *start = parser.current.start;
        bool is_exported = match(&parser, TOKEN_EXPORT);
        if (check(&parser, TOKEN_FUNCTION) || check(&parser, TOKEN_EXTERN)) {
            *function = check(&parser, TOKEN_FUNCTION) ? parse_function(&parser)
                                                       : parse_extern(&parser);
            (*function)->module = module;
            (*function)->is_exported = is_exported;
            function = &(*function)->next;
        } else if (check(&parser, TOKEN_TYPE) || check(&parser, TOKEN_ENUM)) {
            *structure = check(&parser, TOKEN_TYPE) ? parse_structure(&parser)
                                                    : parse_enum(&parser);
            (*structure)->is_exported = is_exported;
            structure = &(*structure)->next;
        } else if (is_exported) {
            report_syntax_error(&parser, DIAG_WRONG_EXPORT);
        } else if (check(&parser, TOKEN_IMPORT)) {
            report_syntax_error(&parser, DIAG_IMPORT_NOT_FIRST);
        } else if (check(&parser, TOKEN_LOCAL)) {
            *global = parse_local(&parser);
            global = &(*global)->next;
        } else {
            report_syntax_error(&parser, DIAG_EXPECTED_DECLARATION);
        }
        resume_module(&parser, start);
    }
    return !has_error(&parser);
}
