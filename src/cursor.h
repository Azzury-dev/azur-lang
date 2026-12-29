// Role: say what surrounds the cursor, for azur lsp.
// Receives: a text, even faulty, and an offset.
// Produces: the word being written, what comes before it, and the call around it.
//
// This uses the tokens and not the tree, which says nothing of the parentheses.

#ifndef AZUR_CURSOR_H
#define AZUR_CURSOR_H

#include "lexer.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *word; // Start of the name being written. The cursor itself if there is none.
    Token before_previous; // The two tokens before word. Kind TOKEN_END_OF_FILE if there is none.
    Token previous;
    bool is_first_of_line; // Nothing before word on its line.
    bool is_in_extern;     // On the line of an extern function.
    bool is_outside; // In a comment, a number or a string: there is nothing to suggest.
    Token string;    // The string around the cursor, perhaps not closed. Otherwise length 0.
    // The name before the innermost open parenthesis, if it is a call. Otherwise length 0.
    Token called;
    int argument; // Index of the argument being written.
} CursorPlace;

CursorPlace cursor_look(const char *text, size_t length, size_t offset);

#endif
