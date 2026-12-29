// Role: a text that grows, for the steps that write a lot of it.
// Receives: pieces of text.
// Produces: all of them, one after the other.

#ifndef AZUR_TEXT_H
#define AZUR_TEXT_H

#include <stddef.h>

// To create with {0}. bytes is NULL as long as nothing is added, even an empty piece.
// There is always a '\0' after the text, not counted in length.
typedef struct {
    char *bytes; // To free with free.
    size_t length;
    size_t capacity;
} Text;

void text_add(Text *text, const char *bytes, size_t length);
void text_add_string(Text *text, const char *string);
void text_add_format(Text *text, const char *format, ...);

#endif
