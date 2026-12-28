// Role: what the files of runtime/std/ cannot write in Azur: files, time, random numbers.
// Receives: the calls of these files, declared there with extern "azur".
// Produces: new strings and arrays, which Azur owns.
//
// Nothing here stops the program: the .azr file checks, then calls error.

#include "runtime.h"
#include "platform.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// --- std/file ---

static int file_error; // errno of the last operation, 0 if it succeeded.

// Empty if the last operation succeeded.
String *azur_rt_file_error(void) {
    const char *text = file_error != 0 ? strerror(file_error) : "";
    return azur_rt_copy_bytes(text, strlen(text));
}

// C would stop at the first '\0' of a path, and use another file.
static bool is_valid_path(const String *path) {
    file_error = strlen(path->bytes) == (size_t)path->length ? 0 : EINVAL;
    return file_error == 0;
}

static FILE *open_file(const String *path, const char *mode) {
    if (!is_valid_path(path)) {
        return NULL;
    }
    FILE *file = fopen(path->bytes, mode);
    file_error = file == NULL ? errno : 0;
    if (file == NULL && azur_sys_is_folder(path->bytes)) {
        file_error = EISDIR; // Windows only says that it refuses.
    }
    return file;
}

// The size is not asked for in advance: that of a pipe or of a file in /proc is unknown.
String *azur_rt_read_file(const String *path) {
    Buffer text = {0};
    FILE *file = open_file(path, "rb");
    if (file != NULL) {
        char bytes[64 * 1024];
        size_t count;
        while ((count = fread(bytes, 1, sizeof(bytes), file)) > 0) {
            azur_rt_buffer_add(&text, bytes, count);
        }
        file_error = ferror(file) ? errno : 0;
        fclose(file);
    }
    String *result = azur_rt_copy_bytes(text.length > 0 ? text.bytes : "",
                                        file_error == 0 ? text.length : 0);
    free(text.bytes);
    return result;
}

void azur_rt_write_file(const String *path, const String *text, bool at_end) {
    FILE *file = open_file(path, at_end ? "ab" : "wb");
    if (file == NULL) {
        return;
    }
    errno = 0;
    bool success = fwrite(text->bytes, 1, (size_t)text->length, file) == (size_t)text->length;
    success = fclose(file) == 0 && success; // A full disk may only show up here.
    file_error = success ? 0 : errno;
}

bool azur_rt_file_exists(const String *path) {
    return is_valid_path(path) && azur_sys_exists(path->bytes);
}

bool azur_rt_is_folder(const String *path) {
    return is_valid_path(path) && azur_sys_is_folder(path->bytes);
}

static void add_name(void *names, const char *name) {
    azur_rt_append_string(names, azur_rt_copy_bytes(name, strlen(name)));
}

// The names of what the folder contains, in any order.
Array *azur_rt_list_folder(const String *path) {
    Array *names = azur_rt_new_array(0, sizeof(String *), true);
    if (is_valid_path(path)) {
        file_error = azur_sys_list_folder(path->bytes, add_name, names);
    }
    return names;
}

void azur_rt_create_folder(const String *path) {
    if (is_valid_path(path)) {
        file_error = azur_sys_create_folder(path->bytes);
    }
}

// A file, or an empty folder.
void azur_rt_remove_file(const String *path) {
    if (is_valid_path(path)) {
        file_error = azur_sys_remove(path->bytes);
    }
}

// --- std/time ---

double azur_rt_now(void) {
    return azur_sys_now();
}

double azur_rt_clock(void) {
    return azur_sys_clock();
}

// seconds is between 0 and one billion.
void azur_rt_sleep(double seconds) {
    fflush(stdout); // What was printed must be visible during the wait.
    azur_sys_sleep(seconds);
}

// Empty if the date does not exist, or if the text is longer than the buffer.
String *azur_rt_format_time(int64_t seconds, const String *pattern, bool is_utc) {
    char text[4096];
    size_t length = 0;
    struct tm date;
    // strftime would stop at a zero byte.
    if (strlen(pattern->bytes) == (size_t)pattern->length &&
        azur_sys_date(seconds, is_utc, &date)) {
        length = azur_sys_format_date(text, sizeof(text), pattern->bytes, &date, is_utc);
    }
    return azur_rt_copy_bytes(text, length);
}

// --- std/math ---

static uint64_t random_state;
static bool has_random_state;

void azur_rt_seed(int64_t seed) {
    random_state = (uint64_t)seed;
    has_random_state = true;
}

// SplitMix64: short, fast, and good enough for a game. Not for secrets.
static uint64_t next_random(void) {
    if (!has_random_state) {
        azur_rt_seed((int64_t)azur_sys_random_seed());
    }
    random_state += 0x9E3779B97F4A7C15;
    uint64_t mixed = random_state;
    mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9;
    mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EB;
    return mixed ^ (mixed >> 31);
}

// From first to last included. first must not be greater than last.
int64_t azur_rt_random(int64_t first, int64_t last) {
    uint64_t range = (uint64_t)last - (uint64_t)first + 1;
    if (range == 0) {
        return (int64_t)next_random(); // Every int is possible.
    }
    // The last numbers, which do not make a full range, would favor the smallest results.
    uint64_t excess = (0 - range) % range;
    uint64_t number = next_random();
    while (number < excess) {
        number = next_random();
    }
    return (int64_t)((uint64_t)first + number % range);
}
