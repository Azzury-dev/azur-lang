// Role: texts, files and whole folders, for main.c and the packages.
// Receives: paths.
// Produces: their content or their fingerprint. No function here prints an error: only the
//           caller knows what the file was for.

#include "files.h"

#include "memory.h"
#include "sha256.h"
#include "system.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

char *format_text(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    int length = vsnprintf(NULL, 0, format, arguments);
    va_end(arguments);

    char *text = allocate((size_t)length + 1);
    va_start(arguments, format);
    vsnprintf(text, (size_t)length + 1, format, arguments);
    va_end(arguments);
    return text;
}

char *copy_start(const char *text, size_t length) {
    const char *end = memchr(text, '\0', length);
    length = end != NULL ? (size_t)(end - text) : length;
    char *copy = allocate(length + 1); // Filled with zeros.
    memcpy(copy, text, length);
    return copy;
}

bool uses_crlf(const char *text) {
    const char *end = strchr(text, '\n');
    return end != NULL && end > text && end[-1] == '\r';
}

char *copy_with_line_ends(const char *text, size_t *length, bool is_crlf) {
    char *copy = allocate(2 * *length + 1); // Filled with zeros.
    char *end = copy;
    for (const char *stop = text + *length; text < stop; text++) {
        if (text[0] == '\r' && text[1] == '\n') {
            continue;
        }
        if (text[0] == '\n' && is_crlf) {
            *end++ = '\r';
        }
        *end++ = *text;
    }
    *length = (size_t)(end - copy);
    return copy;
}

// --- Files ---

// Grows the buffer as needed: asking for the size in advance does not work with every file
// (folder, pipe).
char *read_stream(FILE *stream, size_t *length) {
    size_t capacity = 4096;
    size_t used = 0;
    char *text = allocate(capacity);
    while (true) {
        used += fread(text + used, 1, capacity - used, stream);
        if (ferror(stream)) {
            free(text);
            return NULL;
        }
        if (used < capacity) {
            text[used] = '\0';
            if (length != NULL) {
                *length = used;
            }
            return text;
        }
        char *larger = allocate(2 * capacity);
        memcpy(larger, text, used);
        free(text);
        text = larger;
        capacity *= 2;
    }
}

char *read_file(const char *path, size_t *length) {
    FILE *stream = fopen(path, "rb");
    if (stream == NULL) {
        return NULL;
    }
    char *text = read_stream(stream, length);
    fclose(stream);
    return text;
}

char *find_real_path(const char *path) {
    char *real = system_real_path(path);
    const char *slash = strrchr(path, '/');
    if (real != NULL || slash == NULL) {
        return real != NULL ? real : format_text("%s", path);
    }
    char *folder = copy_start(path, (size_t)(slash - path) + 1);
    char *real_folder = system_real_path(folder);
    free(folder);
    if (real_folder == NULL) {
        return format_text("%s", path);
    }
    bool has_slash = real_folder[strlen(real_folder) - 1] == '/'; // The top of a disk.
    real = format_text("%s%s%s", real_folder, has_slash ? "" : "/", slash + 1);
    free(real_folder);
    return real;
}

// --- Folders ---

// Calls act(path of the element, name, context) for each element of the folder, in order.
// Stops at the first one that returns false.
typedef bool Action(const char *path, const char *name, void *context);

static bool for_each_in(const char *folder, Action *act, void *context) {
    size_t count;
    char **names = system_list_folder(folder, &count);
    if (names == NULL) {
        return false;
    }
    bool success = true;
    for (size_t i = 0; i < count; i++) {
        char *path = format_text("%s/%s", folder, names[i]);
        success = success && act(path, names[i], context);
        free(path);
        free(names[i]);
    }
    free(names);
    return success;
}

static bool remove_if_matching(const char *path, const char *name, void *context) {
    const char *prefix = context;
    return strncmp(name, prefix, strlen(prefix)) != 0 || system_remove_tree(path);
}

bool remove_all(const char *folder, const char *prefix) {
    return for_each_in(folder, remove_if_matching, (void *)prefix);
}

static bool copy_element(const char *path, const char *name, void *context) {
    if (strcmp(name, ".git") == 0 || strcmp(name, "pkg") == 0) {
        return true;
    }
    char *to = format_text("%s/%s", (const char *)context, name);
    bool success = false;
    if (system_is_folder(path)) {
        success = copy_tree(path, to);
    } else if (system_is_file(path)) {
        size_t length;
        char *text = read_file(path, &length);
        success = text != NULL && system_replace_file(to, text, length);
        free(text);
    }
    free(to);
    return success;
}

bool copy_tree(const char *from, const char *to) {
    return system_make_folder(to) && for_each_in(from, copy_element, (void *)to);
}

// --- Fingerprint ---

typedef struct {
    Sha256 sha;
    size_t root_length; // Where the path inside the hashed folder starts.
} TreeHash;

// The lengths separate the name, the content and what follows: two different folders cannot
// give the same bytes.
static bool hash_element(const char *path, const char *name, void *context) {
    (void)name;
    TreeHash *hash = context;
    if (system_is_folder(path)) {
        return for_each_in(path, hash_element, hash);
    }
    size_t length;
    char *text = system_is_file(path) ? read_file(path, &length) : NULL;
    if (text == NULL) {
        return false;
    }
    const char *inner_path = path + hash->root_length;
    char *header = format_text("%zu %s %zu ", strlen(inner_path), inner_path, length);
    sha256_add(&hash->sha, header, strlen(header));
    sha256_add(&hash->sha, text, length);
    free(header);
    free(text);
    return true;
}

char *hash_tree(const char *path) {
    TreeHash hash = {.root_length = strlen(path) + 1};
    sha256_start(&hash.sha);
    if (!system_is_folder(path) || !for_each_in(path, hash_element, &hash)) {
        return NULL;
    }
    char text[SHA256_TEXT_SIZE];
    sha256_finish(&hash.sha, text);
    return format_text("sha256:%s", text);
}
