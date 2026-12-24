// Role: files, folders and other programs, for main.c and the packages.
// Receives: paths and command lines.
// Produces: their content or their result. No function here prints an error: only the
//           caller knows what the file was for.

// Makes visible the Linux system functions: fork, execvp, mkdtemp, scandir...
#define _GNU_SOURCE

#include "files.h"

#include "memory.h"
#include "sha256.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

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

// --- Files ---

// Reads the stream to the end, growing the buffer as needed: asking for the size in advance
// does not work with every file (folder, pipe). Returns NULL if the reading fails.
static char *read_stream(FILE *stream, size_t *length) {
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

static bool is_regular_file(const char *path) {
    struct stat status;
    return lstat(path, &status) == 0 && S_ISREG(status.st_mode);
}

static bool write_all(int descriptor, const char *text, size_t length) {
    FILE *stream = fdopen(descriptor, "wb");
    if (stream == NULL) {
        close(descriptor);
        return false;
    }
    bool success = fwrite(text, 1, length, stream) == length;
    return fclose(stream) == 0 && success; // A full disk may only show up here.
}

static sigset_t stop_signals(void) {
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGHUP);
    sigaddset(&signals, SIGQUIT);
    sigaddset(&signals, SIGPIPE);
    return signals;
}

// Permissions of a new file, according to the settings of the user.
static mode_t default_mode(void) {
    mode_t mask = umask(0); // The only way to read it is to change it.
    umask(mask);
    return 0666 & ~mask;
}

bool is_replaceable(const char *path) {
    return is_regular_file(path) && access(path, W_OK) == 0;
}

// path must not be a link: the link would be replaced, not the file it designates.
bool replace_file(const char *path, const char *text, size_t length) {
    struct stat status = {.st_mode = default_mode()};
    if (stat(path, &status) == 0 && access(path, W_OK) != 0) {
        return false;
    }
    char *temporary = format_text("%s-XXXXXX", path);
    sigset_t signals = stop_signals();
    sigset_t previous; // The caller may already delay them: that must not end here.
    sigprocmask(SIG_BLOCK, &signals, &previous);
    int descriptor = mkstemp(temporary);
    bool success = false;
    if (descriptor >= 0) {
        success = fchmod(descriptor, status.st_mode & 07777) == 0; // Same permissions.
        success = write_all(descriptor, text, length) && success &&
                  rename(temporary, path) == 0;
        if (!success) {
            unlink(temporary);
        }
    }
    sigprocmask(SIG_SETMASK, &previous, NULL);
    free(temporary);
    return success;
}

// --- Folders ---

char *create_unique_folder(const char *prefix) {
    char *path = format_text("%s-XXXXXX", prefix);
    if (mkdtemp(path) == NULL) {
        free(path);
        return NULL;
    }
    return path;
}

bool make_folder(const char *path) {
    return mkdir(path, 0777) == 0;
}

bool is_folder(const char *path) {
    struct stat status;
    return lstat(path, &status) == 0 && S_ISDIR(status.st_mode);
}

static int is_not_dots(const struct dirent *entry) {
    return strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0;
}

// Byte by byte: alphasort depends on the language of the computer.
static int compare_names(const struct dirent **left, const struct dirent **right) {
    return strcmp((*left)->d_name, (*right)->d_name);
}

// Calls act(path of the element, name, context) for each element of the folder, in order.
// Stops at the first one that returns false.
typedef bool Action(const char *path, const char *name, void *context);

static bool for_each_in(const char *folder, Action *act, void *context) {
    struct dirent **entries;
    int count = scandir(folder, &entries, is_not_dots, compare_names);
    if (count < 0) {
        return false;
    }
    bool success = true;
    for (int i = 0; i < count; i++) {
        char *path = format_text("%s/%s", folder, entries[i]->d_name);
        success = success && act(path, entries[i]->d_name, context);
        free(path);
        free(entries[i]);
    }
    free(entries);
    return success;
}

// name starts from the open folder parent: a whole path could exceed the limit of Linux.
static bool remove_at(int parent, const char *name) {
    if (unlinkat(parent, name, 0) == 0 || errno == ENOENT) {
        return true;
    }
    fchmodat(parent, name, 0700, 0); // To be able to empty a read-only folder.
    int descriptor = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    DIR *folder = descriptor >= 0 ? fdopendir(descriptor) : NULL;
    if (folder == NULL) {
        return false;
    }
    bool success = true;
    const struct dirent *entry;
    while ((entry = readdir(folder)) != NULL) {
        success = (!is_not_dots(entry) || remove_at(descriptor, entry->d_name)) && success;
    }
    closedir(folder);
    return success && unlinkat(parent, name, AT_REMOVEDIR) == 0;
}

bool remove_tree(const char *path) {
    return remove_at(AT_FDCWD, path);
}

static bool remove_if_matching(const char *path, const char *name, void *context) {
    const char *prefix = context;
    return strncmp(name, prefix, strlen(prefix)) != 0 || remove_tree(path);
}

bool remove_all(const char *folder, const char *prefix) {
    return for_each_in(folder, remove_if_matching, (void *)prefix);
}

// Linux releases the lock by itself if azur is killed.
int lock_folder(const char *path) {
    int lock = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (lock >= 0 && flock(lock, LOCK_EX) != 0) {
        close(lock);
        return -1;
    }
    return lock;
}

void unlock_folder(int lock) {
    if (lock >= 0) {
        close(lock);
    }
}

static bool copy_element(const char *path, const char *name, void *context) {
    if (strcmp(name, ".git") == 0 || strcmp(name, "pkg") == 0) {
        return true;
    }
    char *to = format_text("%s/%s", (const char *)context, name);
    bool success = false;
    if (is_folder(path)) {
        success = copy_tree(path, to);
    } else if (is_regular_file(path)) {
        size_t length;
        char *text = read_file(path, &length);
        success = text != NULL && replace_file(to, text, length);
        free(text);
    }
    free(to);
    return success;
}

bool copy_tree(const char *from, const char *to) {
    return make_folder(to) && for_each_in(from, copy_element, (void *)to);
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
    if (is_folder(path)) {
        return for_each_in(path, hash_element, hash);
    }
    size_t length;
    char *text = is_regular_file(path) ? read_file(path, &length) : NULL;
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
    if (!is_folder(path) || !for_each_in(path, hash_element, &hash)) {
        return NULL;
    }
    char text[SHA256_TEXT_SIZE];
    sha256_finish(&hash.sha, text);
    return format_text("sha256:%s", text);
}

// --- Other programs ---

void set_signals_delayed(bool delayed) {
    sigset_t signals = stop_signals();
    sigprocmask(delayed ? SIG_BLOCK : SIG_UNBLOCK, &signals, NULL);
}

// In the child. output is where to write what the program prints, or -1.
_Noreturn static void become(char *const *arguments, int output) {
    set_signals_delayed(false); // Ctrl-C must be able to stop it.
    if (output >= 0) {
        dup2(output, STDOUT_FILENO);
        close(output);
    }
    execvp(arguments[0], arguments);
    _exit(127); // Only if the program does not exist.
}

static bool wait_for(pid_t child) {
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            return false;
        }
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool run_command(char *const *arguments, char **output) {
    int ends[2] = {-1, -1};
    if (output != NULL && pipe2(ends, O_CLOEXEC) != 0) {
        return false;
    }
    pid_t child = fork();
    if (child == 0) {
        become(arguments, ends[1]);
    }
    if (output != NULL) {
        close(ends[1]);
        FILE *stream = fdopen(ends[0], "rb");
        *output = stream != NULL ? read_stream(stream, NULL) : NULL;
        if (stream != NULL) {
            fclose(stream);
        }
    }
    return child > 0 && wait_for(child) && (output == NULL || *output != NULL);
}
