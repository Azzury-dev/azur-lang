// Role: first step, split the text into tokens.
// Receives: the content of an .azr file.
// Produces: one token per call to lexer_next, up to TOKEN_END_OF_FILE.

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
    TOKEN_STRING, // Quotes included. See decode_string.
    TOKEN_TEXT,   // `Bob has {hp} HP`, backquotes included. See lexer_next_piece.

    // Keywords
    TOKEN_AND,
    TOKEN_AS,
    TOKEN_BREAK,
    TOKEN_CONTINUE,
    TOKEN_DO,
    TOKEN_ELSE,
    TOKEN_ELSEIF,
    TOKEN_END,
    TOKEN_ENSURES,
    TOKEN_ENUM,
    TOKEN_EXPORT,
    TOKEN_EXTERN,
    TOKEN_FALSE,
    TOKEN_FOR,
    TOKEN_FUNCTION,
    TOKEN_IF,
    TOKEN_IMPORT,
    TOKEN_IN,
    TOKEN_LOCAL,
    TOKEN_MATCH,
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

    // Words reserved for a future version: see is_reserved_word in parser.c.
    TOKEN_CONST,
    TOKEN_REPEAT,
    TOKEN_UNTIL,

    // Operators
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
    TOKEN_PLUS_ASSIGN,
    TOKEN_MINUS_ASSIGN,
    TOKEN_STAR_ASSIGN,
    TOKEN_DOT_DOT_ASSIGN,
    TOKEN_ASSIGN,

    // Punctuation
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
    TOKEN_ARROW,

    TOKEN_KIND_COUNT, // Always last: gives the number of kinds.
} TokenKind;

typedef struct {
    TokenKind kind;
    const char *start;    // Points into the source, which must stay in memory.
    size_t length;
    int line;             // Starting at 1.
    int column;           // Starting at 1, in characters and not in bytes.
    int end_column;       // Column just after the token.
    int64_t int_value;    // Only for TOKEN_INTEGER.
    double float_value;   // Only for TOKEN_FLOAT.
    DiagnosticKind error; // Only for TOKEN_ERROR.
} Token;

// Reading position in the source. To create with lexer_create.
typedef struct {
    const char *current;
    const char *end;
    int line;
    int column;
} Lexer;

// source must be followed by a '\0', not counted in length.
Lexer lexer_create(const char *source, size_t length);

// After a TOKEN_ERROR, lexer_next can still be called: this allows
// reporting several errors in a single compilation.
Token lexer_next(Lexer *lexer);

// Reads a TOKEN_TEXT piece by piece. lexer is on its opening backquote, or on the }
// that closes a value. Gives the text up to the next value, as a TOKEN_STRING whose first
// and last characters are ` { or }. After a piece that ends with {, the value follows.
Token lexer_next_piece(Lexer *lexer);

// Number of bytes of the UTF-8 character at the start of text, or 0 if it is
// invalid. text must not be empty.
size_t utf8_length(SourceText text);

// Text of the token in the source, for error messages.
SourceText token_text(Token token);

// Writes into output the content of a TOKEN_STRING: without quotes, with
// escapes replaced. output must have token.length bytes. Returns the
// length of the content.
size_t decode_string(Token token, char *output);

// Name of a token kind, for display and tests.
const char *token_kind_name(TokenKind kind);

#endif
