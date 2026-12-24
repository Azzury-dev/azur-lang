// Rôle : première étape, découper le texte en jetons.
// Reçoit : le contenu d'un fichier .azr.
// Produit : un jeton à chaque appel de lexer_next, jusqu'à TOKEN_END_OF_FILE.

#ifndef AZUR_LEXER_H
#define AZUR_LEXER_H

#include "diagnostic.h"

#include <stddef.h>
#include <stdint.h>

typedef enum {
    TOKEN_END_OF_FILE,
    TOKEN_ERROR,

    TOKEN_IDENTIFIER,
    TOKEN_INTEGER,
    TOKEN_FLOAT,
    TOKEN_STRING, // Guillemets compris. Voir decode_string.

    // Mots-clés
    TOKEN_AND,
    TOKEN_AS,
    TOKEN_BREAK,
    TOKEN_DO,
    TOKEN_ELSE,
    TOKEN_ELSEIF,
    TOKEN_END,
    TOKEN_ENSURES,
    TOKEN_EXPORT,
    TOKEN_EXTERN,
    TOKEN_FALSE,
    TOKEN_FOR,
    TOKEN_FUNCTION,
    TOKEN_IF,
    TOKEN_IMPORT,
    TOKEN_IN,
    TOKEN_LOCAL,
    TOKEN_NIL,
    TOKEN_NOT,
    TOKEN_OR,
    TOKEN_PCALL,
    TOKEN_REQUIRES,
    TOKEN_RETURN,
    TOKEN_THEN,
    TOKEN_TRUE,
    TOKEN_TYPE,
    TOKEN_WEAK,
    TOKEN_WHILE,

    // Opérateurs
    TOKEN_PLUS,
    TOKEN_MINUS,
    TOKEN_STAR,
    TOKEN_SLASH,
    TOKEN_SLASH_SLASH,
    TOKEN_PERCENT,
    TOKEN_DOT_DOT,
    TOKEN_HASH,
    TOKEN_EQUAL_EQUAL,
    TOKEN_NOT_EQUAL,
    TOKEN_LESS,
    TOKEN_LESS_EQUAL,
    TOKEN_GREATER,
    TOKEN_GREATER_EQUAL,
    TOKEN_ASSIGN,

    // Ponctuation
    TOKEN_LEFT_PAREN,
    TOKEN_RIGHT_PAREN,
    TOKEN_COMMA,
    TOKEN_LEFT_BRACE,
    TOKEN_RIGHT_BRACE,
    TOKEN_LEFT_BRACKET,
    TOKEN_RIGHT_BRACKET,
    TOKEN_COLON,
    TOKEN_DOT,
    TOKEN_QUESTION,

    TOKEN_KIND_COUNT, // Toujours en dernier : donne le nombre de genres.
} TokenKind;

typedef struct {
    TokenKind kind;
    const char *start;    // Pointe dans le source, qui doit rester en mémoire.
    size_t length;
    int line;             // À partir de 1.
    int column;           // À partir de 1, en caractères et non en octets.
    int end_column;       // Colonne juste après le jeton.
    int64_t int_value;    // Seulement pour TOKEN_INTEGER.
    double float_value;   // Seulement pour TOKEN_FLOAT.
    DiagnosticKind error; // Seulement pour TOKEN_ERROR.
} Token;

// Position de lecture dans le source. À créer avec lexer_create.
typedef struct {
    const char *current;
    const char *end;
    int line;
    int column;
} Lexer;

// source doit être suivi d'un '\0', non compté dans length.
Lexer lexer_create(const char *source, size_t length);

// Après un TOKEN_ERROR, on peut continuer d'appeler lexer_next : cela permet
// de signaler plusieurs erreurs en une seule compilation.
Token lexer_next(Lexer *lexer);

// Nombre d'octets du caractère UTF-8 placé au début de text, ou 0 s'il est
// invalide. text ne doit pas être vide.
size_t utf8_length(SourceText text);

// Texte du jeton dans le source, pour les messages d'erreur.
SourceText token_text(Token token);

// Écrit dans output le contenu d'un TOKEN_STRING : sans guillemets, avec les
// échappements remplacés. output doit avoir token.length octets. Renvoie la
// longueur du contenu.
size_t decode_string(Token token, char *output);

// Nom d'un genre de jeton, pour l'affichage et les tests.
const char *token_kind_name(TokenKind kind);

#endif
