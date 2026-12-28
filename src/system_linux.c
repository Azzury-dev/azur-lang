// Role: what the compiler asks of the system, on Linux. See system.h.
// Receives: paths and command lines.
// Produces: their content or their result.

// Makes visible the Linux system functions: fork, execvp, mkdtemp, scandir...
#define _GNU_SOURCE

#include "system.h"

#include "files.h"
#include "memory.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

const char *const system_program_ending = "";

void system_start(void) {
}

// --- Paths ---

char *system_compiler_folder(void) {
    char compiler[PATH_MAX];
    ssize_t length = readlink("/proc/self/exe", compiler, sizeof(compiler) - 1);
    compiler[length > 0 ? length : 0] = '\0';

    char *slash = strrchr(compiler, '/');
    if (slash != NULL) {
        slash[1] = '\0';
    }
    return strdup(compiler);
}

const char *system_temporary_folder(void) {
    const char *folder = getenv("TMPDIR");
    return folder != NULL && folder[0] != '\0' ? folder : "/tmp";
}

void system_clean_path(char *path) {
    (void)path; // On Linux, \ is an ordinary character.
}

bool system_is_absolute(const char *path) {
    return path[0] == '/';
}

bool system_is_harmless(const char *path) {
    (void)path;
    return true;
}

size_t system_root_length(const char *path) {
    return path[0] == '/';
}

char *system_real_path(const char *path) {
    return realpath(path, NULL);
}

// --- Files ---

bool system_exists(const char *path) {
    struct stat status;
    return lstat(path, &status) == 0;
}

bool system_is_file(const char *path) {
    struct stat status;
    return lstat(path, &status) == 0 && S_ISREG(status.st_mode);
}

bool system_is_folder(const char *path) {
    struct stat status;
    return lstat(path, &status) == 0 && S_ISDIR(status.st_mode);
}

bool system_is_same_file(const char *first, const char *second) {
    struct stat first_status;
    struct stat second_status;
    return stat(first, &first_status) == 0 && stat(second, &second_status) == 0 &&
           first_status.st_dev == second_status.st_dev &&
           first_status.st_ino == second_status.st_ino;
}

bool system_is_replaceable(const char *path) {
    return system_is_file(path) && access(path, W_OK) == 0;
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

bool system_replace_file(const char *path, const char *text, size_t length) {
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

bool system_copy_permissions(const char *from, const char *to) {
    struct stat status;
    return stat(from, &status) == 0 && chmod(to, status.st_mode & 07777) == 0;
}

bool system_rename(const char *from, const char *to) {
    return rename(from, to) == 0;
}

bool system_link(const char *path, const char *second) {
    return link(path, second) == 0;
}

// --- Folders ---

char *system_create_unique_folder(const char *prefix) {
    char *path = format_text("%s-XXXXXX", prefix);
    if (mkdtemp(path) == NULL) {
        free(path);
        return NULL;
    }
    return path;
}

bool system_make_folder(const char *path) {
    return mkdir(path, 0777) == 0;
}

bool system_remove_empty_folder(const char *path) {
    return rmdir(path) == 0;
}

static int is_not_dots(const struct dirent *entry) {
    return strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0;
}

// Byte by byte: alphasort depends on the language of the computer.
static int compare_names(const struct dirent **left, const struct dirent **right) {
    return strcmp((*left)->d_name, (*right)->d_name);
}

char **system_list_folder(const char *path, size_t *count) {
    struct dirent **entries;
    int found = scandir(path, &entries, is_not_dots, compare_names);
    if (found < 0) {
        return NULL;
    }
    *count = (size_t)found;
    char **names = allocate((*count + 1) * sizeof(char *)); // Never NULL, even if empty.
    for (size_t i = 0; i < *count; i++) {
        names[i] = strdup(entries[i]->d_name);
        free(entries[i]);
    }
    free(entries);
    return names;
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

bool system_remove_tree(const char *path) {
    return remove_at(AT_FDCWD, path);
}

struct FolderLock {
    int descriptor;
};

FolderLock *system_lock_folder(const char *path) {
    int descriptor = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (descriptor < 0) {
        return NULL;
    }
    if (flock(descriptor, LOCK_EX) != 0) {
        close(descriptor);
        return NULL;
    }
    FolderLock *lock = allocate(sizeof(FolderLock));
    lock->descriptor = descriptor;
    return lock;
}

void system_unlock_folder(FolderLock *lock) {
    if (lock != NULL) {
        close(lock->descriptor);
        free(lock);
    }
}

// --- Other programs ---

void system_set_signals_delayed(bool delayed) {
    sigset_t signals = stop_signals();
    sigprocmask(delayed ? SIG_BLOCK : SIG_UNBLOCK, &signals, NULL);
}

// In the child. output is where to write what the program prints, or -1.
_Noreturn static void become(char *const *arguments, int output) {
    system_set_signals_delayed(false); // Ctrl-C must be able to stop it.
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

bool system_run_command(char *const *arguments, char **output) {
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

// The program replaces azur. Once open, it can be launched even if its file is deleted:
// nothing stays on disk, whatever happens afterwards.
const char *system_run_program(const char *path, char **arguments,
                               void (*delete_files)(void *context), void *context) {
    extern char **environ;
    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    int reason = errno; // The following calls overwrite it.
    delete_files(context);
    if (descriptor >= 0) {
        fexecve(descriptor, arguments, environ);
        reason = errno;
        close(descriptor);
    }
    return strerror(reason);
}

void system_set_variable(const char *name, const char *value) {
    setenv(name, value, true);
}

void system_unset_variable(const char *name) {
    unsetenv(name);
}

// --- Texts ---

void system_open_text(TextStream *text) {
    text->text = NULL;
    text->length = 0;
    text->stream = open_memstream(&text->text, &text->length);
}

void system_flush_text(TextStream *text) {
    fflush(text->stream);
}

void system_close_text(TextStream *text) {
    fclose(text->stream);
    text->stream = NULL;
}
