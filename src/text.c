// Role: a text that grows, for the steps that write a lot of it.
// Receives: pieces of text.
// Produces: all of them, one after the other.

#include "text.h"

#include "memory.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Keeps room for length more bytes, and a '\0'.
static void reserve(Text *text, size_t length) {
    if (text->length + length < text->capacity) {
        return;
    }
    text->capacity = 2 * (text->length + length) + 1;
    char *larger = allocate(text->capacity);
    if (text->bytes != NULL) {
        memcpy(larger, text->bytes, text->length);
    }
    free(text->bytes);
    text->bytes = larger;
}

void text_add(Text *text, const char *bytes, size_t length) {
    reserve(text, length);
    memcpy(text->bytes + text->length, bytes, length);
    text->length += length;
    text->bytes[text->length] = '\0';
}

void text_add_string(Text *text, const char *string) {
    text_add(text, string, strlen(string));
}

void text_add_format(Text *text, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(NULL, 0, format, arguments);
    va_end(arguments);

    reserve(text, (size_t)length + 1);
    va_start(arguments, format);
    vsnprintf(text->bytes + text->length, (size_t)length + 1, format, arguments);
    va_end(arguments);
    text->length += (size_t)length;
}
