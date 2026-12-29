// Role: say where things are as the editors do, for azur lsp.
// Receives: offsets in a text and paths.
// Produces: lines and columns that both start at 0, and addresses like file:///home/bob/main.azr.
//           And the reverse.

#include "locations.h"

#include "files.h"
#include "lexer.h"
#include "system.h"

#include <stdbool.h>
#include <string.h>

// --- Positions ---

// Length of the line end at the start of text, or 0. The editors also accept \r alone.
static size_t line_end_length(const char *text, size_t length) {
    if (length > 1 && text[0] == '\r' && text[1] == '\n') {
        return 2;
    }
    return length > 0 && (text[0] == '\n' || text[0] == '\r') ? 1 : 0;
}

// An invalid byte counts as one character.
static size_t character_length(const char *text, size_t length) {
    size_t bytes = utf8_length((SourceText){text, length});
    return bytes > 0 ? bytes : 1;
}

// The editors hide the mark that some programs of Windows write before the text.
static size_t mark_length(const char *text, size_t length) {
    return (size_t)(lexer_create(text, length).current - text);
}

Position position_of(const char *text, size_t offset) {
    Position position = {0};
    size_t i = mark_length(text, offset);
    while (i < offset) {
        size_t line_end = line_end_length(text + i, offset - i);
        if (line_end > 0) {
            position.line++;
            position.character = 0;
            i += line_end;
            continue;
        }
        size_t bytes = character_length(text + i, offset - i);
        position.character += bytes == 4 ? 2 : 1;
        i += bytes;
    }
    return position;
}

size_t offset_of(const char *text, size_t length, Position position) {
    size_t i = mark_length(text, length);
    for (int line = 0; line < position.line && i < length;) {
        size_t line_end = line_end_length(text + i, length - i);
        line += line_end > 0;
        i += line_end > 0 ? line_end : 1;
    }
    int character = 0;
    while (i < length && character < position.character &&
           line_end_length(text + i, length - i) == 0) {
        size_t bytes = character_length(text + i, length - i);
        character += bytes == 4 ? 2 : 1;
        i += bytes;
    }
    return i;
}

// The same way of counting as the lexer.
size_t offset_of_error(const char *text, size_t length, int line, int column) {
    size_t i = mark_length(text, length);
    for (int current = 1; current < line && i < length; i++) {
        current += text[i] == '\n';
    }
    for (int current = 1; current < column && i < length && text[i] != '\n'; current++) {
        i += character_length(text + i, length - i);
    }
    return i;
}

void write_range(Text *output, const char *text, size_t start, size_t end) {
    Position first = position_of(text, start);
    Position last = position_of(text, end);
    text_add_format(output,
                    "{\"start\":{\"line\":%d,\"character\":%d},"
                    "\"end\":{\"line\":%d,\"character\":%d}}",
                    first.line, first.character, last.line, last.character);
}

// --- Addresses ---

#define FILE_START "file://"

static int hexadecimal_digit(char c) {
    const char *digits = "0123456789abcdef";
    c = c >= 'A' && c <= 'F' ? (char)(c - 'A' + 'a') : c;
    const char *found = c != '\0' ? strchr(digits, c) : NULL;
    return found != NULL ? (int)(found - digits) : -1;
}

// Replaces %20 by a space, and so on.
static void add_decoded(Text *output, const char *text) {
    while (*text != '\0') {
        int high = text[0] == '%' ? hexadecimal_digit(text[1]) : -1;
        int low = high >= 0 ? hexadecimal_digit(text[2]) : -1;
        char byte = low >= 0 ? (char)(16 * high + low) : text[0];
        text_add(output, &byte, 1);
        text += low >= 0 ? 3 : 1;
    }
}

char *path_from_uri(const char *uri) {
    if (strncmp(uri, FILE_START, strlen(FILE_START)) != 0) {
        return format_text("%s", uri);
    }
    const char *rest = uri + strlen(FILE_START);
    Text path = {0};
    if (rest[0] != '/') { // file://computer/folder
        text_add_string(&path, "//");
    }
    add_decoded(&path, rest);
    // /C:/folder is C:/folder on Windows. On Linux, C: is a name like any other.
    bool has_disk = path.bytes[0] == '/' && path.bytes[1] != '/' && path.bytes[1] != '\0' &&
                    system_is_absolute(path.bytes + 1);
    if (has_disk) {
        memmove(path.bytes, path.bytes + 1, path.length); // With the '\0'.
    }
    system_clean_path(path.bytes);
    return path.bytes;
}

static bool is_kept_in_uri(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c != '\0' && strchr("/-._~", c) != NULL);
}

char *uri_from_path(const char *path) {
    if (!system_is_absolute(path)) { // The address of a text that is not in a file.
        return format_text("%s", path);
    }
    bool has_computer = path[0] == '/' && path[1] == '/';
    Text uri = {0};
    text_add_string(&uri, has_computer ? "file:" : path[0] == '/' ? FILE_START : FILE_START "/");
    for (const char *c = path; *c != '\0'; c++) {
        if (is_kept_in_uri(*c)) {
            text_add(&uri, c, 1);
        } else {
            text_add_format(&uri, "%%%02X", (unsigned char)*c);
        }
    }
    return uri.bytes;
}
