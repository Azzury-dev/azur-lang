// Role: read and write JSON, the language of the messages of azur lsp.
// Receives: a JSON text.
// Produces: a tree of values. Or the reverse, for the texts.

#include "json.h"

#include "lexer.h"
#include "memory.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

// The messages of an editor have less than 10 levels. Without a limit, a text of [[[[[... would
// exhaust the stack.
#define MAX_DEPTH 100

typedef struct {
    const char *current;
    const char *end;
    int depth;
} Reader;

// --- Reading ---

static JsonValue *read_value(Reader *reader);

static void skip_spaces(Reader *reader) {
    while (reader->current < reader->end && strchr(" \t\r\n", *reader->current) != NULL &&
           *reader->current != '\0') {
        reader->current++;
    }
}

// The text ends with '\0', so looking at the current character is always allowed.
static bool match(Reader *reader, char expected) {
    skip_spaces(reader);
    if (reader->current >= reader->end || *reader->current != expected) {
        return false;
    }
    reader->current++;
    return true;
}

static bool match_word(Reader *reader, const char *word) {
    size_t length = strlen(word);
    if ((size_t)(reader->end - reader->current) < length ||
        memcmp(reader->current, word, length) != 0) {
        return false;
    }
    reader->current += length;
    return true;
}

// The four digits after \u. Returns -1 if they are wrong.
static int read_code_unit(Reader *reader) {
    int unit = 0;
    for (int i = 0; i < 4; i++) {
        char c = reader->current < reader->end ? *reader->current : '\0';
        int digit = c >= '0' && c <= '9'   ? c - '0'
                    : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                           : -1;
        if (digit < 0) {
            return -1;
        }
        unit = 16 * unit + digit;
        reader->current++;
    }
    return unit;
}

static void add_character(Text *text, int code) {
    char bytes[4];
    size_t length = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    static const int first_byte[] = {0, 0, 0xC0, 0xE0, 0xF0};
    for (size_t i = length - 1; i > 0; i--) {
        bytes[i] = (char)(0x80 | (code & 0x3F));
        code >>= 6;
    }
    bytes[0] = (char)(first_byte[length] | code);
    text_add(text, bytes, length);
}

// What follows \u. A character beyond 0xFFFF is written in two halves; a half alone becomes the
// replacement character, because it does not exist in UTF-8.
static bool read_unicode(Reader *reader, Text *text) {
    int code = read_code_unit(reader);
    if (code < 0) {
        return false;
    }
    if (code >= 0xD800 && code < 0xDC00) {
        Reader before = *reader;
        int second = match_word(reader, "\\u") ? read_code_unit(reader) : -1;
        if (second >= 0xDC00 && second < 0xE000) {
            code = 0x10000 + ((code - 0xD800) << 10) + (second - 0xDC00);
        } else {
            *reader = before;
        }
    }
    add_character(text, code >= 0xD800 && code < 0xE000 ? 0xFFFD : code);
    return true;
}

static bool read_escape(Reader *reader, Text *text) {
    static const char letters[] = "\"\\/bfnrt";
    static const char meanings[] = "\"\\/\b\f\n\r\t";
    char letter = reader->current < reader->end ? *reader->current : '\0';
    reader->current++;
    if (letter == 'u') {
        return read_unicode(reader, text);
    }
    const char *found = letter != '\0' ? strchr(letters, letter) : NULL;
    if (found != NULL) {
        text_add(text, meanings + (found - letters), 1);
    }
    return found != NULL;
}

// After the opening quote. Returns false if the string is wrong; text must be freed anyway.
static bool read_string(Reader *reader, Text *text) {
    text_add(text, "", 0); // An empty string is not NULL.
    while (reader->current < reader->end) {
        const char *start = reader->current;
        while (reader->current < reader->end && *reader->current != '"' &&
               *reader->current != '\\') {
            reader->current++;
        }
        text_add(text, start, (size_t)(reader->current - start));
        if (reader->current == reader->end) {
            return false;
        }
        reader->current++;
        if (reader->current[-1] == '"') {
            return true;
        }
        if (!read_escape(reader, text)) {
            return false;
        }
    }
    return false;
}

// "name":
static char *read_name(Reader *reader) {
    Text name = {0};
    if (match(reader, '"') && read_string(reader, &name) && match(reader, ':')) {
        return name.bytes;
    }
    free(name.bytes);
    return NULL;
}

// After the [ or the {. Fills value->first.
static bool read_list(Reader *reader, JsonValue *value, char closer) {
    if (match(reader, closer)) {
        return true;
    }
    JsonValue **slot = &value->first;
    do {
        char *name = closer == '}' ? read_name(reader) : NULL;
        if (closer == '}' && name == NULL) {
            return false;
        }
        *slot = read_value(reader);
        if (*slot == NULL) {
            free(name);
            return false;
        }
        (*slot)->name = name;
        slot = &(*slot)->next;
    } while (match(reader, ','));
    return match(reader, closer);
}

static bool read_number(Reader *reader, JsonValue *value) {
    char *end;
    char first = reader->current < reader->end ? *reader->current : '\0';
    if (first != '-' && (first < '0' || first > '9')) {
        return false; // strtod also accepts inf and nan.
    }
    value->number = strtod(reader->current, &end);
    bool is_valid = end > reader->current;
    reader->current = end;
    return is_valid;
}

static bool fill_value(Reader *reader, JsonValue *value) {
    if (match(reader, '"')) {
        value->kind = JSON_STRING;
        Text text = {0};
        bool success = read_string(reader, &text);
        value->text = text.bytes;
        value->length = text.length;
        return success;
    }
    if (match(reader, '{')) {
        value->kind = JSON_OBJECT;
        return read_list(reader, value, '}');
    }
    if (match(reader, '[')) {
        value->kind = JSON_ARRAY;
        return read_list(reader, value, ']');
    }
    if (match_word(reader, "null")) {
        value->kind = JSON_NULL;
        return true;
    }
    value->kind = JSON_BOOLEAN;
    if (match_word(reader, "true")) {
        value->number = 1;
        return true;
    }
    if (match_word(reader, "false")) {
        return true;
    }
    value->kind = JSON_NUMBER;
    return read_number(reader, value);
}

static JsonValue *read_value(Reader *reader) {
    JsonValue *value = allocate(sizeof(JsonValue));
    reader->depth++;
    bool success = reader->depth <= MAX_DEPTH && fill_value(reader, value);
    reader->depth--;
    if (!success) {
        json_free(value);
        return NULL;
    }
    return value;
}

JsonValue *json_read(const char *text, size_t length) {
    Reader reader = {.current = text, .end = text + length};
    JsonValue *value = read_value(&reader);
    skip_spaces(&reader);
    if (value != NULL && reader.current != reader.end) {
        json_free(value);
        return NULL;
    }
    return value;
}

void json_free(JsonValue *value) {
    while (value != NULL) {
        JsonValue *next = value->next;
        json_free(value->first);
        free(value->text);
        free(value->name);
        free(value);
        value = next;
    }
}

// --- Looking inside ---

const JsonValue *json_get(const JsonValue *object, const char *name) {
    if (object == NULL || object->kind != JSON_OBJECT) {
        return NULL;
    }
    const JsonValue *value = object->first;
    while (value != NULL && strcmp(value->name, name) != 0) {
        value = value->next;
    }
    return value;
}

const char *json_text(const JsonValue *value) {
    return value != NULL && value->kind == JSON_STRING ? value->text : NULL;
}

int json_int(const JsonValue *value) {
    if (value == NULL || value->kind != JSON_NUMBER) {
        return 0;
    }
    // In C, converting a double that is too large for an int is undefined behavior.
    return value->number >= INT_MAX ? INT_MAX : value->number <= INT_MIN ? INT_MIN
                                                                         : (int)value->number;
}

// --- Writing ---

void json_write(Text *output, const char *bytes, size_t length) {
    text_add(output, "\"", 1);
    SourceText rest = {bytes, length};
    while (rest.length > 0) {
        unsigned char c = (unsigned char)rest.start[0];
        size_t size = utf8_length(rest);
        if (size == 0) {
            text_add_string(output, "\\ufffd"); // JSON must be valid UTF-8.
            size = 1;
        } else if (c == '"' || c == '\\') {
            text_add_format(output, "\\%c", c);
        } else if (c < 0x20) {
            text_add_format(output, "\\u%04x", c);
        } else {
            text_add(output, rest.start, size);
        }
        rest.start += size;
        rest.length -= size;
    }
    text_add(output, "\"", 1);
}

void json_write_string(Text *output, const char *string) {
    json_write(output, string, strlen(string));
}
