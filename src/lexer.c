// Rôle : première étape, découper le texte en jetons.
// Reçoit : le contenu d'un fichier .azr.
// Produit : un jeton à chaque appel de lexer_next, jusqu'à TOKEN_END_OF_FILE.
//
// Le lexer n'affiche rien : une erreur devient un TOKEN_ERROR, que
// l'appelant signale avec diagnostic.c.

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
    {"break", TOKEN_BREAK},   {"export", TOKEN_EXPORT},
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
};

static const char *const token_names[TOKEN_KIND_COUNT] = {
    [TOKEN_END_OF_FILE] = "end of file",
    [TOKEN_ERROR] = "error",
    [TOKEN_IDENTIFIER] = "identifier",
    [TOKEN_INTEGER] = "integer",
    [TOKEN_FLOAT] = "float",
    [TOKEN_STRING] = "string",
    [TOKEN_AND] = "and",
    [TOKEN_AS] = "as",
    [TOKEN_BREAK] = "break",
    [TOKEN_DO] = "do",
    [TOKEN_ELSE] = "else",
    [TOKEN_ELSEIF] = "elseif",
    [TOKEN_END] = "end",
    [TOKEN_ENSURES] = "ensures",
    [TOKEN_EXPORT] = "export",
    [TOKEN_EXTERN] = "extern",
    [TOKEN_FALSE] = "false",
    [TOKEN_FOR] = "for",
    [TOKEN_FUNCTION] = "function",
    [TOKEN_IF] = "if",
    [TOKEN_IMPORT] = "import",
    [TOKEN_IN] = "in",
    [TOKEN_LOCAL] = "local",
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
};

const char *token_kind_name(TokenKind kind) {
    return token_names[kind];
}

SourceText token_text(Token token) {
    return (SourceText){token.start, token.length};
}

// --- Caractères ---
// On n'utilise pas ctype.h : son résultat dépend de la langue du système.

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool is_name_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_name_part(char c) {
    return is_name_start(c) || is_digit(c);
}

// En UTF-8, un caractère accentué occupe plusieurs octets. Tous sauf le
// premier ont la forme binaire 10xxxxxx.
static bool is_utf8_continuation(char c) {
    return ((unsigned char)c & 0xC0) == 0x80;
}

size_t utf8_length(SourceText text) {
    const unsigned char *bytes = (const unsigned char *)text.start;
    unsigned char first = bytes[0];
    if (first < 0x80) {
        return 1;
    }

    // 0x80 à 0xC1 et plus de 0xF4 ne commencent jamais un caractère valide.
    size_t length = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : 2;
    if (first < 0xC2 || first > 0xF4 || length > text.length) {
        return 0;
    }
    for (size_t i = 1; i < length; i++) {
        if (!is_utf8_continuation(text.start[i])) {
            return 0;
        }
    }
    // Écritures trop longues, demi-codes réservés à UTF-16, et codes trop grands.
    bool forbidden = (first == 0xE0 && bytes[1] < 0xA0) ||
                     (first == 0xED && bytes[1] > 0x9F) ||
                     (first == 0xF0 && bytes[1] < 0x90) ||
                     (first == 0xF4 && bytes[1] > 0x8F);
    return forbidden ? 0 : length;
}

// --- Lecture ---

static bool is_at_end(const Lexer *lexer) {
    return lexer->current == lexer->end;
}

// Caractère situé à offset du caractère courant, ou '\0' après la fin.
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

// Avance seulement si le caractère courant est celui attendu.
static bool match(Lexer *lexer, char expected) {
    if (is_at_end(lexer) || *lexer->current != expected) {
        return false;
    }
    advance(lexer);
    return true;
}

static void skip_comment(Lexer *lexer) {
    while (!is_at_end(lexer) && *lexer->current != '\n') {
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

// --- Jetons ---
// Un jeton commence avec begin_token (position), puis se termine avec
// finish_token ou finish_error (genre et longueur).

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
        // On teste avant de calculer : en C, dépasser un entier signé
        // est un comportement indéfini.
        if (value > (INT64_MAX - digit) / 10) {
            return finish_error(lexer, token, DIAG_INTEGER_TOO_LARGE);
        }
        value = value * 10 + digit;
    }
    token.int_value = value;
    return finish_token(lexer, token, TOKEN_INTEGER);
}

static Token finish_float(const Lexer *lexer, Token token) {
    // strtod s'arrête seul après le nombre, dont la forme est déjà vérifiée.
    token.float_value = strtod(token.start, NULL);
    if (isinf(token.float_value)) {
        return finish_error(lexer, token, DIAG_FLOAT_TOO_LARGE);
    }
    return finish_token(lexer, token, TOKEN_FLOAT);
}

// entier : 42 ; float : 3.14, 1e9, 1.5e-3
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
            advance(lexer); // Le e, puis le signe ou le premier chiffre.
            advance(lexer);
            skip_digits(lexer);
        }
    }

    // « 12abc », « 1e » ou « 1. » : une faute de frappe, pas un nombre suivi
    // d'autre chose. « 1..2 » est accepté : .. est un opérateur.
    bool lonely_point = peek(lexer, 0) == '.' && peek(lexer, 1) != '.';
    if (is_name_start(peek(lexer, 0)) || lonely_point) {
        while (is_name_part(peek(lexer, 0)) || peek(lexer, 0) == '.') {
            advance(lexer);
        }
        return finish_error(lexer, token, DIAG_MALFORMED_NUMBER);
    }
    return is_float ? finish_float(lexer, token) : finish_integer(lexer, token);
}

// Caractère désigné par un échappement comme \n, ou '\0' s'il n'existe pas.
static char escaped_character(char letter) {
    switch (letter) {
    case 'n':
        return '\n';
    case 't':
        return '\t';
    case '"':
    case '\\':
        return letter;
    default:
        return '\0';
    }
}

// Lit un caractère d'un texte, échappement compris. Renvoie false s'il est
// invalide.
static bool scan_string_character(Lexer *lexer, DiagnosticKind *error) {
    if (*lexer->current == '\\') {
        advance(lexer);
        *error = DIAG_UNKNOWN_ESCAPE;
        if (is_at_end(lexer) || *lexer->current == '\n') {
            return false; // Le texte n'est pas fermé : scan_string le signalera.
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
    // L'octet nul est refusé, car il marque la fin d'un texte en C.
    return is_escape ? escaped_character(c) != '\0' : length > 0 && c != '\0';
}

// Un caractère invalide ne coupe pas la lecture : reprendre au milieu du texte
// donnerait d'autres erreurs sans rapport.
static Token scan_string(Lexer *lexer, Token token) {
    Token first_error = {0};
    advance(lexer);

    while (!is_at_end(lexer) && *lexer->current != '"' && *lexer->current != '\n') {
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

size_t decode_string(Token token, char *output) {
    const char *end = token.start + token.length - 1; // Le guillemet fermant.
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
    // On prend le caractère UTF-8 entier, pour l'afficher correctement.
    while (is_utf8_continuation(peek(lexer, 0))) {
        advance(lexer);
    }
    return finish_error(lexer, token, DIAG_UNEXPECTED_CHARACTER);
}

static Token scan_symbol(Lexer *lexer, Token token) {
    char c = *lexer->current;
    advance(lexer);

    switch (c) {
    case '+': return finish_token(lexer, token, TOKEN_PLUS);
    case '-': return finish_token(lexer, token, TOKEN_MINUS);
    case '*': return finish_token(lexer, token, TOKEN_STAR);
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
    case '.':
        if (match(lexer, '.')) {
            return finish_token(lexer, token, TOKEN_DOT_DOT);
        }
        return finish_token(lexer, token, TOKEN_DOT);
    case '/':
        if (match(lexer, '/')) {
            return finish_token(lexer, token, TOKEN_SLASH_SLASH);
        }
        return finish_token(lexer, token, TOKEN_SLASH);
    case '=':
        if (match(lexer, '=')) {
            return finish_token(lexer, token, TOKEN_EQUAL_EQUAL);
        }
        return finish_token(lexer, token, TOKEN_ASSIGN);
    case '~':
        if (match(lexer, '=')) {
            return finish_token(lexer, token, TOKEN_NOT_EQUAL);
        }
        return scan_unexpected(lexer, token);
    case '<':
        if (match(lexer, '=')) {
            return finish_token(lexer, token, TOKEN_LESS_EQUAL);
        }
        return finish_token(lexer, token, TOKEN_LESS);
    case '>':
        if (match(lexer, '=')) {
            return finish_token(lexer, token, TOKEN_GREATER_EQUAL);
        }
        return finish_token(lexer, token, TOKEN_GREATER);
    default:
        return scan_unexpected(lexer, token);
    }
}

Lexer lexer_create(const char *source, size_t length) {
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
    return scan_symbol(lexer, token);
}
