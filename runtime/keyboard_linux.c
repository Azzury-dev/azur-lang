// Role: read the keys on Linux. See keyboard.h.
// Receives: the terminal, or a file given as input.
// Produces: the name of a key.
//
// A terminal normally waits for Enter, and shows what is typed. We only change this while waiting
// for a key: whatever happens to the program elsewhere, the terminal is as it was. During the
// wait, a signal can stop the program, with Ctrl-C for example: we receive it, put the terminal
// back, then send it again.

#define _GNU_SOURCE // Makes ppoll visible.

#include "keyboard.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

// The bytes of one key come together, even through a slow connection.
#define REST_MILLISECONDS 50

static const int signals[] = {SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGTSTP};
#define SIGNAL_COUNT (sizeof(signals) / sizeof(signals[0]))

// What must be put back after the wait.
typedef struct {
    struct termios mode;
    sigset_t blocked;
    struct sigaction actions[SIGNAL_COUNT];
} Terminal;

static volatile sig_atomic_t received; // The signal that ended the wait, or 0.

static void note_signal(int signal_number) {
    received = signal_number;
}

// The signals stay blocked, except during ppoll: none can come between two lines of this file.
static void start_reading(Terminal *terminal) {
    sigset_t blocked;
    sigemptyset(&blocked);
    for (size_t i = 0; i < SIGNAL_COUNT; i++) {
        sigaddset(&blocked, signals[i]);
    }
    sigprocmask(SIG_BLOCK, &blocked, &terminal->blocked);
    received = 0;
    for (size_t i = 0; i < SIGNAL_COUNT; i++) {
        struct sigaction action = {.sa_handler = note_signal};
        sigaction(signals[i], NULL, &terminal->actions[i]);
        if (terminal->actions[i].sa_handler != SIG_IGN) { // Ignored by nohup, for example.
            sigaction(signals[i], &action, NULL);
        }
    }
    struct termios mode = terminal->mode;
    mode.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    mode.c_cc[VMIN] = 1;
    mode.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &mode);
}

static void stop_reading(const Terminal *terminal) {
    tcsetattr(STDIN_FILENO, TCSANOW, &terminal->mode);
    for (size_t i = 0; i < SIGNAL_COUNT; i++) {
        sigaction(signals[i], &terminal->actions[i], NULL);
    }
    sigprocmask(SIG_SETMASK, &terminal->blocked, NULL);
}

static int read_terminal_byte(void *context, bool is_rest) {
    const Terminal *terminal = context;
    struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};
    const struct timespec rest = {.tv_nsec = REST_MILLISECONDS * 1000000L};
    int count = 0;
    do {
        count = ppoll(&input, 1, is_rest ? &rest : NULL, &terminal->blocked);
    } while (count < 0 && errno == EINTR && received == 0);
    unsigned char byte;
    return count > 0 && read(STDIN_FILENO, &byte, 1) == 1 ? byte : AZUR_NO_BYTE;
}

static int read_file_byte(void *context, bool is_rest) {
    (void)context;
    (void)is_rest;
    int byte = getchar(); // Shares what read_line has already read in advance.
    return byte != EOF ? byte : AZUR_NO_BYTE;
}

bool azur_sys_read_key(char *key) {
    Terminal terminal;
    if (tcgetattr(STDIN_FILENO, &terminal.mode) != 0) {
        return azur_key_from_bytes(read_file_byte, NULL, key);
    }
    while (true) {
        start_reading(&terminal);
        bool is_found = azur_key_from_bytes(read_terminal_byte, &terminal, key);
        stop_reading(&terminal);
        int signal_number = received;
        if (signal_number != 0) {
            raise(signal_number); // Usually the end. After Ctrl-Z, we come back with fg.
        }
        if (is_found || signal_number == 0) {
            return is_found;
        }
    }
}
