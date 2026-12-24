// Rôle : réécrire un source avec une présentation régulière, pour azur fmt.
// Reçoit : le texte d'un fichier .azr que le parser accepte.
// Produit : le même programme, avec les mêmes commentaires et d'autres espaces.
//
// On travaille sur les jetons et non sur l'arbre, qui ne garde ni les commentaires ni les
// parenthèses. Les retours à la ligne de l'auteur sont conservés. Il reste deux choix à
// faire : le retrait de chaque ligne, et l'espace entre deux jetons d'une même ligne.

#include "format.h"

#include "diagnostic.h"
#include "lexer.h"
#include "memory.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define INDENT_WIDTH 2

// Un bloc, une parenthèse, un crochet ou une accolade pas encore fermé.
typedef struct {
    TokenKind kind;
    size_t indent; // Retrait de la ligne où il s'ouvre : celui de la ligne qui le ferme.
    bool is_type;  // Accolade d'un type, comme {int} : pas d'espaces à l'intérieur.
} Opening;

typedef struct {
    FormattedText output;
    Opening *openings; // Le dernier ouvert est à la fin.
    size_t opening_count;
    size_t opening_capacity;
    size_t line_indent;
    Token before_previous;
    Token previous; // Genre TOKEN_END_OF_FILE au début du fichier.
} Formatter;

// --- Texte produit ---

// Garde toujours un '\0' après le texte, exigé par le lexer.
static void append(FormattedText *text, const char *bytes, size_t length) {
    if (text->length + length >= text->capacity) {
        text->capacity = 2 * (text->length + length) + 1;
        char *larger = allocate(text->capacity);
        if (text->bytes != NULL) {
            memcpy(larger, text->bytes, text->length);
        }
        free(text->bytes);
        text->bytes = larger;
    }
    memcpy(text->bytes + text->length, bytes, length);
    text->length += length;
}

// Commence une ligne. line_breaks compte les retours à la ligne de l'auteur : on garde au
// plus une ligne vide, et aucune au début du fichier.
static void begin_line(Formatter *formatter, int line_breaks, size_t indent) {
    if (formatter->output.length > 0) {
        append(&formatter->output, "\n\n", line_breaks > 1 ? 2 : 1);
    }
    for (size_t i = 0; i < indent * INDENT_WIDTH; i++) {
        append(&formatter->output, " ", 1);
    }
    formatter->line_indent = indent;
}

// --- Blocs ouverts ---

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

static bool is_opener(const Formatter *formatter, Token token) {
    switch (token.kind) {
    case TOKEN_FUNCTION: // extern "m" function n'a ni corps ni end.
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

// Accolade d'un type : après « : », dans function {string}.nom, ou dans un autre type,
// comme {{int}}.
static bool opens_type(const Formatter *formatter, Token token) {
    const Opening *outer = last_opening(formatter);
    TokenKind previous = formatter->previous.kind;
    return token.kind == TOKEN_LEFT_BRACE &&
           (previous == TOKEN_COLON || previous == TOKEN_FUNCTION ||
            (previous == TOKEN_LEFT_BRACE && outer != NULL && outer->is_type));
}

// --- Retrait d'une ligne ---

static size_t content_indent(const Formatter *formatter) {
    const Opening *opening = last_opening(formatter);
    return opening != NULL ? opening->indent + 1 : 0;
}

static bool is_binary_operator(TokenKind kind) {
    return kind == TOKEN_AND || kind == TOKEN_OR ||
           (kind >= TOKEN_PLUS && kind <= TOKEN_ASSIGN && kind != TOKEN_HASH);
}

// Cette ligne continue-t-elle l'instruction de la précédente ? Les virgules entre
// parenthèses ou accolades ne comptent pas : leur contenu a déjà son retrait.
static bool continues_line(const Formatter *formatter, Token token) {
    const Opening *opening = last_opening(formatter);
    bool in_list = opening != NULL && (opening->kind == TOKEN_LEFT_PAREN ||
                                       opening->kind == TOKEN_LEFT_BRACE ||
                                       opening->kind == TOKEN_LEFT_BRACKET);
    TokenKind previous = formatter->previous.kind;
    if (in_list && (previous == opening->kind || previous == TOKEN_COMMA)) {
        return false; // Début d'un élément, même s'il commence par un moins.
    }
    return is_binary_operator(token.kind) || token.kind == TOKEN_DOT ||
           token.kind == TOKEN_COLON || is_binary_operator(previous) ||
           previous == TOKEN_NOT || previous == TOKEN_HASH || previous == TOKEN_DOT ||
           previous == TOKEN_COLON || previous == TOKEN_COMMA || previous == TOKEN_RETURN;
}

static size_t token_indent(const Formatter *formatter, Token token) {
    const Opening *opening = last_opening(formatter);
    bool is_outside = is_closer(token.kind) || token.kind == TOKEN_ELSE ||
                      token.kind == TOKEN_ELSEIF || token.kind == TOKEN_THEN ||
                      token.kind == TOKEN_DO;
    if (is_outside && opening != NULL) {
        return opening->indent;
    }
    return content_indent(formatter) + (continues_line(formatter, token) ? 1 : 0);
}

// --- Espace entre deux jetons ---

// Après un tel jeton, « ( » est un appel, « [ » un accès et « - » une soustraction.
static bool ends_value(TokenKind kind) {
    switch (kind) {
    case TOKEN_IDENTIFIER:
    case TOKEN_INTEGER:
    case TOKEN_FLOAT:
    case TOKEN_STRING:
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

// Dépend seulement des jetons, jamais des espaces de l'auteur : une seconde mise en forme
// ne change donc rien. next est le jeton qui suit token.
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
    case TOKEN_COLON: // texte:upper(), mais nom: string.
        return next.kind != TOKEN_LEFT_PAREN;
    case TOKEN_MINUS: // Un moins unaire colle à sa valeur, mais -- serait un commentaire.
        return ends_value(formatter->before_previous.kind) || token.kind == TOKEN_MINUS;
    default:
        break;
    }
    bool is_call = previous == TOKEN_TYPE || previous == TOKEN_PCALL || ends_value(previous);
    bool can_touch = token.kind == TOKEN_LEFT_PAREN || token.kind == TOKEN_LEFT_BRACKET;
    return !(can_touch && is_call);
}

// --- Parcours du source ---

static bool is_blank(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Écrit le commentaire placé à start, et renvoie sa fin.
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
        append(&formatter->output, " ", 1);
    }
    append(&formatter->output, start, (size_t)(last - start));
    return line_end;
}

// Écrit les commentaires placés entre deux jetons. Renvoie le nombre de retours à la ligne
// entre le dernier commentaire, ou le jeton d'avant, et le jeton qui suit.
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
        begin_line(formatter, line_breaks, token_indent(formatter, token));
    } else if (needs_space(formatter, token, next)) {
        append(&formatter->output, " ", 1);
    }
    append(&formatter->output, token.start, token.length);

    if (is_closer(token.kind) && formatter->opening_count > 0) {
        formatter->opening_count--;
    } else if (is_opener(formatter, token)) {
        push_opening(formatter, (Opening){.kind = token.kind,
                                          .indent = formatter->line_indent,
                                          .is_type = opens_type(formatter, token)});
    }
    formatter->before_previous = formatter->previous;
    formatter->previous = token;
}

// --- Vérification ---

static bool has_same_tokens(const char *source, size_t length, const FormattedText *text) {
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

// Compare tout sauf les espaces : les commentaires, que le lexer ne donne pas, sont donc
// tous là.
static bool has_same_characters(const char *source, size_t length,
                                const FormattedText *text) {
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

FormattedText format_source(const char *source, size_t length) {
    Formatter formatter = {0};
    append(&formatter.output, "", 0); // Un fichier vide donne un texte vide, pas NULL.
    Lexer lexer = lexer_create(source, length);
    const char *position = source; // Fin du dernier jeton écrit.
    Token token = lexer_next(&lexer);
    while (token.kind != TOKEN_END_OF_FILE) {
        Token next = lexer_next(&lexer);
        int line_breaks = write_comments(&formatter, position, token.start);
        write_token(&formatter, token, next, line_breaks);
        position = token.start + token.length;
        token = next;
    }
    write_comments(&formatter, position, source + length);
    if (formatter.output.length > 0) {
        append(&formatter.output, "\n", 1);
    }
    free(formatter.openings);

    // Le fichier de l'auteur va être remplacé : mieux vaut s'arrêter que l'abîmer.
    if (!has_same_tokens(source, length, &formatter.output) ||
        !has_same_characters(source, length, &formatter.output)) {
        diagnostic_report_tool(DIAG_INTERNAL, "azur fmt");
        exit(EXIT_FAILURE);
    }
    return formatter.output;
}
