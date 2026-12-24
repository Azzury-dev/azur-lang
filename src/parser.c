// Rôle : deuxième étape, construire l'arbre du programme.
// Reçoit : le contenu d'un fichier .azr, qu'il fait découper par le lexer.
// Produit : un Program, ou des erreurs dans diagnostics.
//
// Il y a une fonction par règle de grammaire. Chacune regarde le jeton
// courant, consomme les siens et renvoie un nœud.
//
// À la première erreur de syntaxe, le jeton courant devient la fin du fichier.
// Toutes les fonctions en cours se terminent alors d'elles-mêmes, sans avoir
// à tester un échec après chaque appel. L'arbre incomplet est jeté à la fin.

#include "parser.h"

typedef struct {
    Diagnostics *diagnostics;
    Lexer lexer;
    Token previous; // Dernier jeton consommé.
    Token current;  // Prochain jeton à consommer.
    int depth; // Nombre de blocs et d'expressions en cours de lecture.
} Parser;

// --- Jetons ---

// Prochain jeton valide. Les erreurs du lexer sont signalées puis sautées.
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
    parser->previous = parser->current;
    parser->current = next_valid_token(parser);
}

static bool check(const Parser *parser, TokenKind kind) {
    return parser->current.kind == kind;
}

// Consomme le jeton courant seulement s'il est du genre voulu.
static bool match(Parser *parser, TokenKind kind) {
    if (!check(parser, kind)) {
        return false;
    }
    advance(parser);
    return true;
}

// --- Erreurs ---

// Position du jeton courant, s'il est lui-même la faute ou si l'oubli est juste
// avant lui. Mais s'il commence une autre ligne, l'oubli est à la fin de la
// ligne précédente : on montre alors la suite du dernier jeton consommé.
static SourcePosition error_position(const Parser *parser, DiagnosticKind kind) {
    Token previous = parser->previous;
    Token current = parser->current;
    bool current_is_wrong = kind == DIAG_EXPECTED_STATEMENT ||
                            kind == DIAG_EXPECTED_FUNCTION;

    if (current_is_wrong || current.line == previous.line) {
        return (SourcePosition){parser->diagnostics, current.line, current.column};
    }
    int after_previous = previous.column + (int)previous.length;
    return (SourcePosition){parser->diagnostics, previous.line, after_previous};
}

// Lit le reste du fichier sans l'analyser, pour signaler quand même les
// erreurs du lexer qui s'y trouvent.
static void stop_parsing(Parser *parser) {
    while (!check(parser, TOKEN_END_OF_FILE)) {
        parser->current = next_valid_token(parser);
    }
}

// Après une première erreur, les suivantes n'en sont souvent que l'effet : on ne
// les signale pas.
static bool has_error(const Parser *parser) {
    return parser->diagnostics->count > 0;
}

static void report_syntax_error(Parser *parser, DiagnosticKind kind) {
    if (!has_error(parser)) {
        diagnostic_report_syntax(error_position(parser, kind), kind,
                                 token_text(parser->current));
    }
    stop_parsing(parser);
}

static void expect(Parser *parser, TokenKind kind) {
    if (match(parser, kind)) {
        return;
    }
    if (!has_error(parser)) {
        diagnostic_report_missing_symbol(error_position(parser, DIAG_EXPECTED_SYMBOL),
                                         token_kind_name(kind),
                                         token_text(parser->current));
    }
    stop_parsing(parser);
}

// opener est le mot-clé du bloc à fermer : function, if, while ou for.
static void expect_end(Parser *parser, Token opener) {
    if (match(parser, TOKEN_END)) {
        return;
    }
    if (!has_error(parser)) {
        diagnostic_report_missing_end(error_position(parser, DIAG_MISSING_END),
                                      token_kind_name(opener.kind), opener.line,
                                      token_text(parser->current));
    }
    stop_parsing(parser);
}

// Sert aux noms et aux types, qui sont aussi des noms pour le lexer. error est
// l'erreur à signaler si le jeton courant n'en est pas un.
static Token expect_identifier(Parser *parser, DiagnosticKind error) {
    Token token = parser->current;
    if (!match(parser, TOKEN_IDENTIFIER)) {
        report_syntax_error(parser, error);
    }
    return token;
}

// --- Profondeur ---
// Deux mesures sont nécessaires. depth limite la récursion du parser :
// parenthèses, blocs imbriqués. height limite la hauteur de l'arbre, car
// 1 + 1 + 1 + ... se lit avec une simple boucle mais donne un arbre profond.

static void report_too_deep(Parser *parser, Token token) {
    if (!has_error(parser)) {
        SourcePosition position = {parser->diagnostics, token.line, token.column};
        diagnostic_report_too_deep(position, AST_MAX_DEPTH);
    }
    stop_parsing(parser);
}

// À appeler avant toute lecture récursive, avec leave_level après. En cas
// d'excès, le jeton courant devient la fin du fichier, ce qui arrête tout.
static void enter_level(Parser *parser) {
    parser->depth++;
    if (parser->depth > AST_MAX_DEPTH) {
        report_too_deep(parser, parser->current);
    }
}

static void leave_level(Parser *parser) {
    parser->depth--;
}

static int max_height(int height, const Expression *child) {
    return child != NULL && child->height > height ? child->height : height;
}

// À appeler quand les enfants d'une expression sont en place.
static void update_height(Parser *parser, Expression *expression) {
    int height = max_height(0, expression->left);
    height = max_height(height, expression->right);
    for (const Expression *argument = expression->arguments; argument != NULL;
         argument = argument->next) {
        height = max_height(height, argument);
    }

    expression->height = height + 1;
    if (expression->height > AST_MAX_DEPTH) {
        report_too_deep(parser, expression->token);
    }
}

// --- Expressions ---

static Expression *parse_expression(Parser *parser);

// Plus le nombre est grand, plus l'opérateur est prioritaire. 0 : ce jeton
// n'est pas un opérateur binaire. not, # et le moins unaire passent avant tous
// ceux-ci : voir parse_unary.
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

// appel = NOM "(" [expression {"," expression}] ")"
// Le nom est déjà consommé, et le jeton courant est la parenthèse ouvrante.
static Expression *parse_call(Parser *parser, Token name) {
    Expression *call = ast_new_expression(EXPRESSION_CALL, name);
    expect(parser, TOKEN_LEFT_PAREN);
    if (match(parser, TOKEN_RIGHT_PAREN)) {
        return call;
    }

    call->arguments = parse_expression(parser);
    Expression *last = call->arguments;
    // Si une expression manque (NULL), le jeton courant est déjà la fin du
    // fichier : la boucle s'arrête donc avant d'utiliser last.
    while (match(parser, TOKEN_COMMA)) {
        last->next = parse_expression(parser);
        last = last->next;
    }
    update_height(parser, call);
    expect(parser, TOKEN_RIGHT_PAREN);
    return call;
}

// primaire = ENTIER | FLOAT | TEXTE | "true" | "false" | NOM | appel | "(" expression ")"
// Renvoie NULL en cas d'erreur.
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
        return ast_new_expression(EXPRESSION_STRING, token);
    case TOKEN_TRUE:
    case TOKEN_FALSE:
        advance(parser);
        return ast_new_expression(EXPRESSION_BOOLEAN, token);
    case TOKEN_IDENTIFIER:
        advance(parser);
        if (check(parser, TOKEN_LEFT_PAREN)) {
            return parse_call(parser, token);
        }
        return ast_new_expression(EXPRESSION_VARIABLE, token);
    case TOKEN_LEFT_PAREN: {
        advance(parser);
        // Pas de nœud pour les parenthèses : la forme de l'arbre suffit.
        Expression *inside = parse_expression(parser);
        expect(parser, TOKEN_RIGHT_PAREN);
        return inside;
    }
    default:
        report_syntax_error(parser, DIAG_EXPECTED_EXPRESSION);
        return NULL;
    }
}

// unaire = ("not" | "-" | "#") unaire | primaire
static Expression *parse_unary(Parser *parser) {
    Expression *expression;

    // Toute expression imbriquée passe par ici : un seul contrôle suffit.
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

// Lit une suite d'opérations dont la priorité est au moins minimum.
//
// Exemple avec 1 + 2 * 3 : après « 1 + », la partie droite est lue avec un
// minimum plus grand que la priorité de +. Elle prend donc « 2 * 3 » en entier.
// Avec 1 - 2 - 3, elle s'arrête à 2, ce qui donne bien (1 - 2) - 3.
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

// --- Instructions ---

static Statement *parse_block(Parser *parser);

// local = "local" NOM [":" TYPE] "=" expression
static Statement *parse_local(Parser *parser) {
    expect(parser, TOKEN_LOCAL);
    Token name = expect_identifier(parser, DIAG_EXPECTED_NAME);
    Statement *statement = ast_new_statement(STATEMENT_LOCAL, name);

    if (match(parser, TOKEN_COLON)) {
        statement->has_type = true;
        statement->type_name = expect_identifier(parser, DIAG_EXPECTED_TYPE);
    }
    expect(parser, TOKEN_ASSIGN);
    statement->value = parse_expression(parser);
    return statement;
}

// if = "if" expression "then" bloc {"elseif" expression "then" bloc}
//      ["else" bloc] "end"
// Appelée aussi sur chaque elseif. opener reste le if de départ, car un seul
// end ferme toute la chaîne.
static Statement *parse_if(Parser *parser, Token opener) {
    Statement *statement = ast_new_statement(STATEMENT_IF, parser->current);
    advance(parser);
    statement->value = parse_expression(parser);
    expect(parser, TOKEN_THEN);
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

// while = "while" expression "do" bloc "end"
static Statement *parse_while(Parser *parser) {
    Token opener = parser->current;
    Statement *statement = ast_new_statement(STATEMENT_WHILE, opener);
    advance(parser);
    statement->value = parse_expression(parser);
    expect(parser, TOKEN_DO);
    statement->body = parse_block(parser);
    expect_end(parser, opener);
    return statement;
}

// for = "for" NOM "=" expression "," expression ["," expression] "do" bloc "end"
static Statement *parse_for(Parser *parser) {
    Token opener = parser->current;
    advance(parser);
    Token name = expect_identifier(parser, DIAG_EXPECTED_NAME);
    Statement *statement = ast_new_statement(STATEMENT_FOR, name);

    expect(parser, TOKEN_ASSIGN);
    statement->value = parse_expression(parser);
    expect(parser, TOKEN_COMMA);
    statement->limit = parse_expression(parser);
    if (match(parser, TOKEN_COMMA)) {
        statement->step = parse_expression(parser);
    }
    expect(parser, TOKEN_DO);
    statement->body = parse_block(parser);
    expect_end(parser, opener);
    return statement;
}

// function n'est jamais permis dans un bloc : si on en voit un, c'est que le
// end de la fonction précédente a été oublié.
static bool is_at_block_end(const Parser *parser) {
    return check(parser, TOKEN_END) || check(parser, TOKEN_ELSE) ||
           check(parser, TOKEN_ELSEIF) || check(parser, TOKEN_FUNCTION) ||
           check(parser, TOKEN_END_OF_FILE);
}

// return = "return" [expression]
// Toujours en dernier dans son bloc, comme en Lua. Sinon, on ne saurait pas si
// ce qui suit un return seul est sa valeur ou une autre instruction.
static Statement *parse_return(Parser *parser) {
    Statement *statement = ast_new_statement(STATEMENT_RETURN, parser->current);
    advance(parser);

    if (!is_at_block_end(parser)) {
        statement->value = parse_expression(parser);
    }
    if (!is_at_block_end(parser)) {
        report_syntax_error(parser, DIAG_RETURN_NOT_LAST);
    }
    return statement;
}

// break = "break"
// Toujours en dernier dans son bloc, comme return : ce qui suivrait ne serait
// jamais exécuté.
static Statement *parse_break(Parser *parser) {
    Statement *statement = ast_new_statement(STATEMENT_BREAK, parser->current);
    advance(parser);
    if (!is_at_block_end(parser)) {
        report_syntax_error(parser, DIAG_BREAK_NOT_LAST);
    }
    return statement;
}

// affectation = NOM "=" expression
// Un appel peut aussi servir d'instruction.
static Statement *parse_assign_or_call(Parser *parser) {
    Token name = parser->current;
    advance(parser);

    if (check(parser, TOKEN_LEFT_PAREN)) {
        Statement *call = ast_new_statement(STATEMENT_CALL, name);
        call->value = parse_call(parser, name);
        return call;
    }

    Statement *assign = ast_new_statement(STATEMENT_ASSIGN, name);
    if (match(parser, TOKEN_ASSIGN)) {
        assign->value = parse_expression(parser);
    } else {
        report_syntax_error(parser, DIAG_EXPECTED_ASSIGN_OR_CALL);
    }
    return assign;
}

// Renvoie NULL en cas d'erreur.
static Statement *parse_statement(Parser *parser) {
    switch (parser->current.kind) {
    case TOKEN_LOCAL:
        return parse_local(parser);
    case TOKEN_IF:
        return parse_if(parser, parser->current);
    case TOKEN_WHILE:
        return parse_while(parser);
    case TOKEN_FOR:
        return parse_for(parser);
    case TOKEN_BREAK:
        return parse_break(parser);
    case TOKEN_RETURN:
        return parse_return(parser);
    case TOKEN_IDENTIFIER:
        return parse_assign_or_call(parser);
    default:
        report_syntax_error(parser, DIAG_EXPECTED_STATEMENT);
        return NULL;
    }
}

// bloc = {instruction}
// Ne consomme pas le mot-clé qui termine le bloc. Renvoie NULL s'il est vide.
static Statement *parse_block(Parser *parser) {
    Statement *first = NULL;
    // Désigne la case où ranger la prochaine instruction : d'abord first,
    // puis le next de la dernière instruction ajoutée.
    Statement **slot = &first;

    while (!is_at_block_end(parser)) {
        // Tout bloc imbriqué passe par ici : un seul contrôle suffit.
        enter_level(parser);
        Statement *statement = parse_statement(parser);
        leave_level(parser);
        if (statement == NULL) {
            break;
        }
        *slot = statement;
        slot = &statement->next;
    }
    return first;
}

// --- Fonctions ---

// paramètres = "(" [NOM ":" TYPE {"," NOM ":" TYPE}] ")"
static Parameter *parse_parameters(Parser *parser) {
    Parameter *first = NULL;
    Parameter **slot = &first; // Même principe que dans parse_block.

    expect(parser, TOKEN_LEFT_PAREN);
    if (match(parser, TOKEN_RIGHT_PAREN)) {
        return NULL;
    }
    do {
        Token name = expect_identifier(parser, DIAG_EXPECTED_NAME);
        expect(parser, TOKEN_COLON);
        Token type_name = expect_identifier(parser, DIAG_EXPECTED_TYPE);
        *slot = ast_new_parameter(name, type_name);
        slot = &(*slot)->next;
    } while (match(parser, TOKEN_COMMA));

    expect(parser, TOKEN_RIGHT_PAREN);
    return first;
}

// fonction = "function" NOM paramètres [":" TYPE] bloc "end"
static Function *parse_function(Parser *parser) {
    Token opener = parser->current;
    expect(parser, TOKEN_FUNCTION);
    Function *function = ast_new_function(expect_identifier(parser, DIAG_EXPECTED_NAME));
    function->parameters = parse_parameters(parser);

    if (match(parser, TOKEN_COLON)) {
        function->has_return_type = true;
        function->return_type_name = expect_identifier(parser, DIAG_EXPECTED_TYPE);
    }
    function->body = parse_block(parser);
    expect_end(parser, opener);
    return function;
}

// programme = {fonction}
bool parser_parse(Diagnostics *diagnostics, const char *source, size_t length,
                  Program *program) {
    Parser parser = {.diagnostics = diagnostics, .lexer = lexer_create(source, length)};
    parser.current = next_valid_token(&parser);

    program->functions = NULL;
    Function **slot = &program->functions; // Même principe que dans parse_block.
    while (check(&parser, TOKEN_FUNCTION)) {
        *slot = parse_function(&parser);
        slot = &(*slot)->next;
    }
    if (!check(&parser, TOKEN_END_OF_FILE)) {
        report_syntax_error(&parser, DIAG_EXPECTED_FUNCTION);
    }

    if (has_error(&parser)) {
        ast_free_program(program);
        return false;
    }
    return true;
}
