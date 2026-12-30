// Role: what a compiled Azur program asks of the system, on Linux. See platform.h.
// Receives: texts in UTF-8.
// Produces: C values.

// Makes the Linux functions visible: memmem, getline, sigaltstack...
#define _GNU_SOURCE

#include "platform.h"

#include "platform_linux.h"

#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

// --- Infinite recursion ---
// Each call in progress takes a bit of the stack, whose size is limited. When it is full,
// Linux sends SIGSEGV. A check at each call would slow fib(40) down by 22 %: so we catch
// this signal instead, which costs nothing.

// Address close to the start of the stack, which grows towards smaller addresses.
static char *stack_start;

// The stack is full: the function that receives the signal needs its own.
static char signal_stack[64 * 1024];

char *azur_sys_stack_guard;

void (*azur_sys_put_terminal_back)(void);

static bool is_stack_overflow(const char *address) {
    if (azur_sys_stack_guard != NULL) {
        return address >= azur_sys_stack_guard &&
               address < azur_sys_stack_guard + AZUR_GUARD_SIZE;
    }
    struct rlimit limit;
    if (getrlimit(RLIMIT_STACK, &limit) != 0 || limit.rlim_cur == RLIM_INFINITY) {
        return false;
    }
    // Margin on both sides: the system also puts the environment in the stack, and a function
    // may write slightly beyond the end.
    const int64_t margin = 8 * 1024 * 1024;
    int64_t distance = (stack_start - address) - (int64_t)limit.rlim_cur;
    return distance > -margin && distance < margin;
}

static void handle_segfault(int signal_number, siginfo_t *information, void *context) {
    (void)context;
    if (azur_sys_put_terminal_back != NULL) {
        azur_sys_put_terminal_back();
    }
    if (is_stack_overflow(information->si_addr)) {
        fflush(stdout); // What print has already written must not be lost.
        ssize_t written =
            write(STDERR_FILENO, azur_rt_stack_message, strlen(azur_rt_stack_message));
        (void)written; // Nothing more to do if even stderr is closed.
        _exit(EXIT_FAILURE);
    }
    // Fault of a C library: the program crashes normally on return.
    signal(signal_number, SIG_DFL);
}

void azur_sys_start(void) {
    stack_start = __builtin_frame_address(0);
    stack_t stack = {.ss_sp = signal_stack, .ss_size = sizeof(signal_stack)};
    sigaltstack(&stack, NULL);
    struct sigaction action = {.sa_sigaction = handle_segfault,
                               .sa_flags = SA_SIGINFO | SA_ONSTACK};
    sigemptyset(&action.sa_mask);
    sigaction(SIGSEGV, &action, NULL);
}

// --- Texts ---

char *azur_sys_read_line(size_t *length) {
    if (azur_sys_put_terminal_back != NULL) { // To see what is typed.
        azur_sys_put_terminal_back();
    }
    char *line = NULL;
    size_t capacity = 0;
    ssize_t count = getline(&line, &capacity, stdin);
    if (count < 0) {
        free(line);
        return NULL;
    }
    *length = (size_t)count;
    if (count > 0 && line[count - 1] == '\n') {
        --*length;
    }
    return line;
}

const char *azur_sys_find(const char *bytes, size_t length, const char *searched,
                          size_t searched_length) {
    return memmem(bytes, length, searched, searched_length);
}

// --- Files ---

bool azur_sys_exists(const char *path) {
    struct stat status;
    return stat(path, &status) == 0;
}

bool azur_sys_is_folder(const char *path) {
    struct stat status;
    return stat(path, &status) == 0 && S_ISDIR(status.st_mode);
}

int azur_sys_create_folder(const char *path) {
    return mkdir(path, 0777) == 0 ? 0 : errno;
}

int azur_sys_remove(const char *path) {
    return remove(path) == 0 ? 0 : errno;
}

int azur_sys_list_folder(const char *path, void (*add)(void *context, const char *name),
                         void *context) {
    DIR *folder = opendir(path);
    if (folder == NULL) {
        return errno;
    }
    struct dirent *entry;
    while ((entry = readdir(folder)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
            add(context, entry->d_name);
        }
    }
    closedir(folder);
    return 0;
}

// --- Time and random numbers ---

static double read_clock(clockid_t clock) {
    struct timespec time;
    clock_gettime(clock, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}

double azur_sys_now(void) {
    return read_clock(CLOCK_REALTIME);
}

double azur_sys_clock(void) {
    return read_clock(CLOCK_MONOTONIC);
}

void azur_sys_sleep(double seconds) {
    struct timespec left = {.tv_sec = (time_t)seconds};
    left.tv_nsec = (long)((seconds - (double)left.tv_sec) * 1e9);
    while (nanosleep(&left, &left) != 0 && errno == EINTR) {
    }
}

bool azur_sys_date(int64_t seconds, bool is_utc, struct tm *date) {
    time_t time = (time_t)seconds;
    return (is_utc ? gmtime_r(&time, date) : localtime_r(&time, date)) != NULL;
}

size_t azur_sys_format_date(char *text, size_t size, const char *pattern, const struct tm *date,
                            bool is_utc) {
    (void)is_utc; // date knows it.
    return strftime(text, size, pattern, date);
}

uint64_t azur_sys_random_seed(void) {
    uint64_t seed = 0;
    if (getrandom(&seed, sizeof(seed), 0) != sizeof(seed)) {
        seed = (uint64_t)time(NULL);
    }
    return seed;
}

// --- Network ---

bool azur_sys_wait_socket(intptr_t socket, bool must_write, int milliseconds) {
    struct pollfd descriptor = {.fd = (int)socket, .events = must_write ? POLLOUT : POLLIN};
    return poll(&descriptor, 1, milliseconds) != 0;
}

// Each distribution has its place. They are those that libcurl looks for when it is built.
const char *azur_sys_certificates(void) {
    static const char *const files[] = {
        "/etc/ssl/certs/ca-certificates.crt",   // Debian, Ubuntu, Arch
        "/etc/pki/tls/certs/ca-bundle.crt",     // Fedora, Red Hat
        "/etc/ssl/ca-bundle.pem",               // openSUSE
        "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
        "/etc/ssl/cert.pem",                    // Alpine
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        if (access(files[i], R_OK) == 0) {
            return files[i];
        }
    }
    return NULL;
}
