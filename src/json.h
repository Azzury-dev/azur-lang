// Role: read and write JSON, the language of the messages of azur lsp.
// Receives: a JSON text.
// Produces: a tree of values. Or the reverse, for the texts: the rest is written directly by the
//           caller.

#ifndef AZUR_JSON_H
#define AZUR_JSON_H

#include "text.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    JSON_NULL,
    JSON_BOOLEAN,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT,
} JsonKind;

typedef struct JsonValue JsonValue;
struct JsonValue {
    JsonKind kind;
    double number;    // 1 or 0 for a boolean.
    char *text;       // For a string, in UTF-8, followed by '\0'.
    size_t length;    // Of text, which can also contain '\0'.
    char *name;       // In an object, the name of this value.
    JsonValue *first; // What an array or an object contains, chained by next.
    JsonValue *next;
};

// Returns NULL if text is not JSON. It must be followed by '\0', not counted in length.
JsonValue *json_read(const char *text, size_t length);
void json_free(JsonValue *value); // NULL is allowed.

// These three accept NULL and any kind of value: a message can lack what we look for.
const JsonValue *json_get(const JsonValue *object, const char *name); // NULL if absent.
const char *json_text(const JsonValue *value);                        // NULL if not a string.
int json_int(const JsonValue *value);                                 // 0 if not a number.

// Writes bytes between quotes.
void json_write(Text *output, const char *bytes, size_t length);
void json_write_string(Text *output, const char *string);

#endif
