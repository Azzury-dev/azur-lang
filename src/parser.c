// Rôle : deuxième étape, construire l'arbre du programme.
// Reçoit : le contenu d'un fichier .azr, qu'il fait découper par le lexer.
// Produit : un Module rempli, ou des erreurs dans diagnostics.
//
// Il y a une fonction par règle de grammaire. Chacune regarde le jeton
// courant, consomme les siens et renvoie un nœud.
//
// À la première erreur de syntaxe, le jeton courant devient la fin du fichier.
// Toutes les fonctions en cours se terminent alors d'elles-mêmes, sans avoir
// à tester un échec après chaque appel. L'arbre incomplet est jeté à la fin.

#include "parser.h"

#include <string.h>

typedef struct {
    Diagnostics *diagnostics;
    Lexer lexer;
    Token previous; // Dernier jeton consommé.
    Token current;  // Prochain jeton à consommer.
    int depth; // Nombre de blocs et d'expressions en cours de lecture.
    TypeList *types; // Reçoit tous les types créés.
    Module *module;  // Fichier en cours de lecture.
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
                            kind == DIAG_EXPECTED_DECLARATION;

    if (current_is_wrong || current.line == previous.line) {
        return (SourcePosition){parser->diagnostics, current.line, current.column};
    }
    return (SourcePosition){parser->diagnostics, previous.line, previous.end_column};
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

static Token expect_name(Parser *parser) {
    Token token = parser->current;
    if (!match(parser, TOKEN_IDENTIFIER)) {
        report_syntax_error(parser, DIAG_EXPECTED_NAME);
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
        height = max_height(height, argument->entry_key);
    }

    expression->height = height + 1;
    if (expression->height > AST_MAX_DEPTH) {
        report_too_deep(parser, expression->token);
    }
}

// --- Modules importés ---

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

// Le jeton courant est-il le point de joueur.creer, où name est un module importé ?
static bool is_module_access(const Parser *parser, Token name) {
    return check(parser, TOKEN_DOT) && is_module(parser, name);
}

// Nom d'une variable, d'une fonction ou d'un type que l'auteur déclare. Si c'était aussi
// celui d'un module, joueur.x serait ambigu.
static Token expect_new_name(Parser *parser) {
    Token name = expect_name(parser);
    if (is_module(parser, name)) {
        SourcePosition position = {parser->diagnostics, name.line, name.column};
        diagnostic_report_source(position, DIAG_NAME_OF_MODULE, token_text(name));
        stop_parsing(parser);
    }
    return name;
}

// --- Types ---

static Type *parse_type(Parser *parser);

// "{" type "}" ou "{" "[" type "]" ":" type "}"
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
        if (check(parser, TOKEN_COLON)) { // {string: int}, sans crochets.
            report_syntax_error(parser, DIAG_WRONG_ARRAY_TYPE);
        }
    }
    expect(parser, TOKEN_RIGHT_BRACE);
    return type;
}

// type = ([NOM "."] NOM | type de table) ["?"]
static Type *parse_type(Parser *parser) {
    Token token = parser->current;
    Type *type;

    enter_level(parser);
    if (check(parser, TOKEN_LEFT_BRACE)) {
        type = parse_table_type(parser);
    } else {
        if (!match(parser, TOKEN_IDENTIFIER)) {
            report_syntax_error(parser, DIAG_EXPECTED_TYPE);
        }
        if (is_module_access(parser, token)) {
            advance(parser);
            type = types_new_imported(parser->types, token, expect_name(parser));
        } else {
            type = types_new_named(parser->types, token);
        }
        // int[] et array<int> viennent d'autres langages.
        if (check(parser, TOKEN_LEFT_BRACKET) || check(parser, TOKEN_LESS)) {
            report_syntax_error(parser, DIAG_WRONG_ARRAY_TYPE);
        }
    }
    // Deux ? sont lus mais refusés par le vérificateur, dont le message est plus clair.
    for (int i = 0; i < 2 && match(parser, TOKEN_QUESTION); i++) {
        type = types_new_optional(parser->types, type, token);
    }
    leave_level(parser);
    return type;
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

// Jeton après le jeton courant, sans rien consommer.
static TokenKind next_kind(const Parser *parser) {
    Lexer copy = parser->lexer;
    return lexer_next(&copy).kind;
}

// valeur = [NOM "=" | "[" expression "]" "="] expression
static Expression *parse_table_entry(Parser *parser) {
    Token name = {0};
    Expression *key = NULL;
    if (match(parser, TOKEN_LEFT_BRACKET)) {
        key = parse_expression(parser);
        expect(parser, TOKEN_RIGHT_BRACKET);
        expect(parser, TOKEN_ASSIGN);
    } else if (check(parser, TOKEN_IDENTIFIER) && next_kind(parser) == TOKEN_ASSIGN) {
        name = parser->current;
        advance(parser);
        advance(parser);
    }
    Expression *value = parse_expression(parser);
    if (value == NULL) {
        ast_free_expression(key);
        return NULL;
    }
    value->entry_name = name;
    value->entry_key = key;
    return value;
}

// table = "{" [valeur {"," valeur} [","]] "}"
static Expression *parse_table(Parser *parser) {
    Expression *table = ast_new_expression(EXPRESSION_TABLE, parser->current);
    Expression **slot = &table->arguments; // Même principe que dans parse_block.
    expect(parser, TOKEN_LEFT_BRACE);

    while (!check(parser, TOKEN_RIGHT_BRACE)) {
        *slot = parse_table_entry(parser);
        if (*slot == NULL) {
            break;
        }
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
// Les ajoute à la fin de la liste de call, où slot désigne la prochaine case libre.
static void parse_argument_list(Parser *parser, Expression *call, Expression **slot) {
    do {
        *slot = parse_expression(parser);
        if (*slot == NULL) {
            return; // Le jeton courant est déjà la fin du fichier.
        }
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

static bool is_lua_library(Token name) {
    const char *libraries[] = {"io", "table", "string", "math", "os"};
    for (size_t i = 0; i < sizeof(libraries) / sizeof(libraries[0]); i++) {
        if (strlen(libraries[i]) == name.length &&
            memcmp(libraries[i], name.start, name.length) == 0) {
            return true;
        }
    }
    return false;
}

// access est suivi d'une parenthèse : l'auteur appelle une méthode avec un point, ou bien
// une fonction de Lua comme io.read.
static void report_call_with_dot(Parser *parser, const Expression *access) {
    Token owner = access->left->token;
    if (access->left->kind != EXPRESSION_VARIABLE || !is_lua_library(owner)) {
        report_syntax_error(parser, DIAG_CALL_WITH_DOT);
        return;
    }
    if (!has_error(parser)) {
        const char *end = access->token.start + access->token.length;
        diagnostic_report_unknown(
            (SourcePosition){parser->diagnostics, owner.line, owner.column},
            DIAG_LUA_FUNCTION, (SourceText){owner.start, (size_t)(end - owner.start)},
            (SourceText){0});
    }
    stop_parsing(parser);
}

// "." NOM. Le point est déjà consommé.
static Expression *parse_field_access(Parser *parser, Expression *owner) {
    Expression *access = ast_new_expression(EXPRESSION_FIELD, expect_name(parser));
    access->left = owner;
    if (check(parser, TOKEN_LEFT_PAREN)) {
        report_call_with_dot(parser, access);
    }
    return access;
}

// "[" expression "]". Le crochet ouvrant est déjà consommé.
static Expression *parse_index_access(Parser *parser, Expression *owner) {
    Expression *access = ast_new_expression(EXPRESSION_INDEX, parser->previous);
    access->left = owner;
    access->right = parse_expression(parser);
    expect(parser, TOKEN_RIGHT_BRACKET);
    return access;
}

// ":" NOM arguments. Les deux-points sont déjà consommés.
static Expression *parse_method_call(Parser *parser, Expression *receiver) {
    Expression *call = ast_new_expression(EXPRESSION_METHOD_CALL, expect_name(parser));
    call->arguments = receiver;
    parse_arguments(parser, call, &receiver->next);
    return call;
}

// accès = début {"." NOM | "[" expression "]" | ":" NOM arguments}
static Expression *parse_accesses(Parser *parser, Expression *start) {
    while (true) {
        if (match(parser, TOKEN_DOT)) {
            start = parse_field_access(parser, start);
        } else if (match(parser, TOKEN_LEFT_BRACKET)) {
            start = parse_index_access(parser, start);
        } else if (match(parser, TOKEN_COLON)) {
            start = parse_method_call(parser, start);
        } else {
            return start;
        }
        update_height(parser, start);
    }
}

// Suite de NOM, déjà consommé : l'appel d'une fonction de ce fichier ou, avec un point, d'un
// module importé. Les arguments restent à lire.
static Expression *parse_callee(Parser *parser, Token name) {
    if (!is_module_access(parser, name)) {
        return ast_new_expression(EXPRESSION_CALL, name);
    }
    advance(parser);
    Expression *call = ast_new_expression(EXPRESSION_CALL, expect_name(parser));
    call->module = name;
    return call;
}

// nom = [NOM "."] NOM arguments avec ses accès | NOM avec ses accès
static Expression *parse_name(Parser *parser) {
    Token token = parser->current;
    advance(parser);
    Expression *start;
    if (check(parser, TOKEN_LEFT_PAREN) || is_module_access(parser, token)) {
        start = parse_callee(parser, token);
        parse_arguments(parser, start, &start->arguments);
    } else {
        start = ast_new_expression(EXPRESSION_VARIABLE, token);
    }
    return parse_accesses(parser, start);
}

// primaire = ENTIER | FLOAT | TEXTE | "true" | "false" | "nil" | table | nom
//          | "(" expression ")" avec ses accès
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
    case TOKEN_NIL:
        advance(parser);
        return ast_new_expression(EXPRESSION_NIL, token);
    case TOKEN_IDENTIFIER:
        return parse_name(parser);
    case TOKEN_TYPE: { // type(x) : seul mot-clé qui est aussi une fonction, comme en Luau.
        advance(parser);
        Expression *call = ast_new_expression(EXPRESSION_CALL, token);
        parse_arguments(parser, call, &call->arguments);
        return parse_accesses(parser, call);
    }
    case TOKEN_LEFT_BRACE:
        return parse_table(parser);
    case TOKEN_LEFT_PAREN: {
        advance(parser);
        // Pas de nœud pour les parenthèses : la forme de l'arbre suffit.
        Expression *inside = parse_expression(parser);
        expect(parser, TOKEN_RIGHT_PAREN);
        return inside != NULL ? parse_accesses(parser, inside) : NULL;
    }
    case TOKEN_FUNCTION:
        report_syntax_error(parser, DIAG_ANONYMOUS_FUNCTION);
        return NULL;
    case TOKEN_PCALL:
        report_syntax_error(parser, DIAG_PCALL_IN_EXPRESSION);
        return NULL;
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

// pcall = "pcall" "(" [NOM "."] NOM {"," expression} ")"
// L'arbre contient l'appel protégé, comme s'il était écrit f(x).
static Statement *parse_pcall(Parser *parser) {
    Statement *statement = ast_new_statement(STATEMENT_PCALL, parser->current);
    expect(parser, TOKEN_PCALL);
    expect(parser, TOKEN_LEFT_PAREN);
    Expression *call = parse_callee(parser, expect_name(parser));
    statement->value = call;
    if (match(parser, TOKEN_COMMA)) {
        parse_argument_list(parser, call, &call->arguments);
    } else if (!match(parser, TOKEN_RIGHT_PAREN)) {
        report_syntax_error(parser, DIAG_PCALL_ARGUMENTS);
    }
    return statement;
}

// Suite de « local ok », quand le jeton courant est une virgule ou que pcall suit le signe =.
// noms = {"," NOM} "=" pcall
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

// local = "local" NOM [":" TYPE] "=" expression
//       | "local" NOM noms
static Statement *parse_local(Parser *parser) {
    expect(parser, TOKEN_LOCAL);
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

static bool is_iterator(Token name) {
    return name.kind == TOKEN_IDENTIFIER &&
           ((name.length == strlen("pairs") && memcmp(name.start, "pairs", name.length) == 0) ||
            (name.length == strlen("ipairs") && memcmp(name.start, "ipairs", name.length) == 0));
}

// Suite de « for first ».
// pour_chaque = "for" NOM ["," NOM] "in" ("pairs" | "ipairs") "(" expression ")" "do" bloc "end"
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
    expect(parser, TOKEN_DO);
    statement->body = parse_block(parser);
    expect_end(parser, opener);
    return statement;
}

// for = "for" NOM "=" expression "," expression ["," expression] "do" bloc "end"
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
    expect(parser, TOKEN_DO);
    statement->body = parse_block(parser);
    expect_end(parser, opener);
    return statement;
}

// function, type, extern et export ne sont jamais permis dans un bloc : si on en voit un, c'est que le
// end de la fonction précédente a été oublié.
static bool is_at_block_end(const Parser *parser) {
    return check(parser, TOKEN_END) || check(parser, TOKEN_ELSE) ||
           check(parser, TOKEN_ELSEIF) || check(parser, TOKEN_FUNCTION) ||
           check(parser, TOKEN_TYPE) || check(parser, TOKEN_EXTERN) ||
           check(parser, TOKEN_EXPORT) ||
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

// affectation = NOM {accès} "=" expression
// Un appel peut aussi servir d'instruction.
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
    case TOKEN_PCALL:
        return parse_pcall(parser);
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
    case TOKEN_REQUIRES:
    case TOKEN_ENSURES:
        report_syntax_error(parser, DIAG_MISPLACED_CONTRACT);
        return NULL;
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

// --- Déclarations ---

// champ = ["weak"] NOM ":" type
static Field *parse_field(Parser *parser) {
    bool is_weak = match(parser, TOKEN_WEAK);
    Token name = expect_name(parser);
    expect(parser, TOKEN_COLON);
    Field *field = ast_new_field(name, parse_type(parser));
    field->is_weak = is_weak;
    return field;
}

// déclaration de type = "type" NOM "=" "{" champ {"," champ} [","] "}"
static Structure *parse_structure(Parser *parser) {
    expect(parser, TOKEN_TYPE);
    Structure *structure = ast_new_structure(expect_new_name(parser));
    Field **slot = &structure->fields; // Même principe que dans parse_block.
    unsigned index = 0;

    expect(parser, TOKEN_ASSIGN);
    expect(parser, TOKEN_LEFT_BRACE);
    do {
        *slot = parse_field(parser);
        (*slot)->index = index++;
        slot = &(*slot)->next;
    } while (match(parser, TOKEN_COMMA) && !check(parser, TOKEN_RIGHT_BRACE));
    expect(parser, TOKEN_RIGHT_BRACE);
    return structure;
}

// paramètres = "(" [NOM ":" TYPE {"," NOM ":" TYPE}] ")"
static Parameter *parse_parameters(Parser *parser) {
    Parameter *first = NULL;
    Parameter **slot = &first; // Même principe que dans parse_block.

    expect(parser, TOKEN_LEFT_PAREN);
    if (match(parser, TOKEN_RIGHT_PAREN)) {
        return NULL;
    }
    do {
        Token name = expect_new_name(parser);
        if (!match(parser, TOKEN_COLON)) {
            report_syntax_error(parser, DIAG_PARAMETER_WITHOUT_TYPE);
        }
        *slot = ast_new_parameter(name, parse_type(parser));
        slot = &(*slot)->next;
    } while (match(parser, TOKEN_COMMA));

    expect(parser, TOKEN_RIGHT_PAREN);
    return first;
}

// signature = paramètres [":" type]
static void parse_signature(Parser *parser, Function *function) {
    function->parameters = parse_parameters(parser);
    if (match(parser, TOKEN_COLON)) {
        function->return_type = parse_type(parser);
    }
}

// fonction extern = "extern" TEXTE "function" NOM signature
static Function *parse_extern(Parser *parser) {
    expect(parser, TOKEN_EXTERN);
    Token library = parser->current;
    if (!match(parser, TOKEN_STRING)) {
        report_syntax_error(parser, DIAG_EXPECTED_LIBRARY);
    }
    expect(parser, TOKEN_FUNCTION);
    Function *function = ast_new_function(expect_new_name(parser));
    function->library = library;
    parse_signature(parser, function);
    return function;
}

// contrats = {("requires" | "ensures") expression}
static Contract *parse_contracts(Parser *parser) {
    Contract *first = NULL;
    Contract **slot = &first; // Même principe que dans parse_block.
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

// fonction = "function" [type "."] NOM signature contrats bloc "end"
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
    parse_signature(parser, function);
    function->contracts = parse_contracts(parser);
    function->body = parse_block(parser);
    expect_end(parser, opener);
    return function;
}

// import = "import" TEXTE "as" NOM
static Import *parse_import(Parser *parser) {
    expect(parser, TOKEN_IMPORT);
    Token path = parser->current;
    if (!match(parser, TOKEN_STRING)) {
        report_syntax_error(parser, DIAG_EXPECTED_PATH);
    }
    expect(parser, TOKEN_AS);
    return ast_new_import(path, expect_name(parser));
}

// module = {import} {["export"] fonction | ["export"] fonction extern
//          | ["export"] déclaration de type | local}
bool parser_parse(Diagnostics *diagnostics, Module *module, TypeList *types) {
    Parser parser = {.diagnostics = diagnostics,
                     .lexer = lexer_create(module->source, module->length),
                     .types = types,
                     .module = module};
    parser.current = next_valid_token(&parser);

    // Même principe que dans parse_block.
    Function **function = &module->functions;
    Structure **structure = &module->structures;
    Statement **global = &module->globals;
    Import **import = &module->imports;
    while (check(&parser, TOKEN_IMPORT)) {
        *import = parse_import(&parser);
        import = &(*import)->next;
    }
    while (!check(&parser, TOKEN_END_OF_FILE)) {
        bool is_exported = match(&parser, TOKEN_EXPORT);
        if (check(&parser, TOKEN_FUNCTION) || check(&parser, TOKEN_EXTERN)) {
            *function = check(&parser, TOKEN_FUNCTION) ? parse_function(&parser)
                                                       : parse_extern(&parser);
            (*function)->module = module;
            (*function)->is_exported = is_exported;
            function = &(*function)->next;
        } else if (check(&parser, TOKEN_TYPE)) {
            *structure = parse_structure(&parser);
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
    }
    return !has_error(&parser);
}
