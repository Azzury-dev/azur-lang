// Role: read the keys on Linux. See keyboard.h.
// Receives: the terminal, or a file given as input.
// Produces: the name of a key.
//
// A terminal normally waits for Enter, and shows what is typed. During a wait, it does neither: we
// call it quiet. It is put back as soon as the key is there.
//
// With a limit of time, for a game that asks for a key again and again, it stays quiet between two
// calls: otherwise a key pressed at this moment would be written over the game. It is then put
// back when the program stops, reads a line, or waits without a limit.
//
// A signal can stop the program, with Ctrl-C for example: we receive it, put the terminal back,
// then send it again.

#define _GNU_SOURCE // Makes ppoll visible.

#include "keyboard.h"

#include "platform.h"
#include "platform_linux.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

// The bytes of one key come together, even through a slow connection.
#define REST_MILLISECONDS 50

static const int signals[] = {SIGINT,  SIGQUIT, SIGTERM, SIGHUP,
                              SIGTSTP, SIGPIPE, SIGABRT};
#define SIGNAL_COUNT (sizeof(signals) / sizeof(signals[0]))

// What must be put back. Not in a parameter: a function that receives a signal has none.
static struct termios usual_mode;
static struct sigaction usual_actions[SIGNAL_COUNT];

static volatile sig_atomic_t is_waiting;
static volatile sig_atomic_t received; // The signal that ended the wait, or 0.

typedef struct {
    sigset_t blocked; // By the program, before the wait.
    bool has_limit;
    double end; // For azur_sys_clock, if has_limit.
} Wait;

static void put_back(void) {
    tcsetattr(STDIN_FILENO, TCSANOW, &usual_mode);
    for (size_t i = 0; i < SIGNAL_COUNT; i++) {
        sigaction(signals[i], &usual_actions[i], NULL);
    }
    azur_sys_put_terminal_back = NULL;
}

static void put_back_at_exit(void) {
    if (azur_sys_put_terminal_back != NULL) {
        azur_sys_put_terminal_back();
    }
}

static void handle_signal(int signal_number) {
    if (is_waiting) {
        received = signal_number;
    } else {
        put_back();
        raise(signal_number); // Has its usual effect as soon as this function ends.
    }
}

static void make_quiet(void) {
    tcgetattr(STDIN_FILENO, &usual_mode);
    struct sigaction action = {.sa_handler = handle_signal, .sa_flags = SA_RESTART};
    sigfillset(&action.sa_mask);
    for (size_t i = 0; i < SIGNAL_COUNT; i++) {
        sigaction(signals[i], NULL, &usual_actions[i]);
        if (usual_actions[i].sa_handler != SIG_IGN) { // Ignored by nohup, for example.
            sigaction(signals[i], &action, NULL);
        }
    }
    struct termios mode = usual_mode;
    mode.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    mode.c_iflag &= ~(tcflag_t)IXON; // Otherwise Ctrl-S would freeze the output.
    mode.c_cc[VMIN] = 1;
    mode.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &mode);
}

// The signals stay blocked, except during ppoll: none can come between two lines of this file.
static void start_waiting(Wait *wait) {
    sigset_t blocked;
    sigemptyset(&blocked);
    for (size_t i = 0; i < SIGNAL_COUNT; i++) {
        sigaddset(&blocked, signals[i]);
    }
    sigprocmask(SIG_BLOCK, &blocked, &wait->blocked);
    if (azur_sys_put_terminal_back == NULL) {
        make_quiet();
    }
    received = 0;
    is_waiting = 1;
}

static void stop_waiting(const Wait *wait) {
    static bool is_registered = false;
    is_waiting = 0;
    if (wait->has_limit && received == 0) {
        azur_sys_put_terminal_back = put_back;
        if (!is_registered) {
            atexit(put_back_at_exit);
            is_registered = true;
        }
    } else {
        put_back();
    }
    sigprocmask(SIG_SETMASK, &wait->blocked, NULL);
}

static struct timespec time_left(const Wait *wait) {
    double seconds = wait->end - azur_sys_clock();
    if (seconds <= 0) {
        return (struct timespec){0};
    }
    time_t whole = (time_t)seconds;
    return (struct timespec){.tv_sec = whole, .tv_nsec = (long)((seconds - (double)whole) * 1e9)};
}

static int read_terminal_byte(void *context, bool is_rest) {
    if (received != 0) { // It came in the middle of a key: no other wait.
        return AZUR_NO_BYTE;
    }
    const Wait *wait = context;
    struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};
    bool has_limit = is_rest || wait->has_limit;
    int count = 0;
    do {
        struct timespec limit = is_rest ? (struct timespec){.tv_nsec = REST_MILLISECONDS * 1000000L}
                                        : time_left(wait);
        count = ppoll(&input, 1, has_limit ? &limit : NULL, &wait->blocked);
    } while (count < 0 && errno == EINTR && received == 0);
    if (count == 0 && !is_rest) {
        return AZUR_TOO_LATE;
    }
    unsigned char byte;
    return count > 0 && read(STDIN_FILENO, &byte, 1) == 1 ? byte : AZUR_NO_BYTE;
}

bool azur_sys_read_key(double seconds, char *key) {
    if (!isatty(STDIN_FILENO)) {
        return azur_key_from_file(key);
    }
    Wait wait = {.has_limit = seconds >= 0, .end = azur_sys_clock() + seconds};
    while (true) {
        start_waiting(&wait);
        bool is_found = azur_key_from_bytes(read_terminal_byte, &wait, key);
        stop_waiting(&wait);
        int signal_number = received;
        if (signal_number != 0) {
            raise(signal_number); // Usually the end. After Ctrl-Z, we come back with fg.
        }
        if (is_found || signal_number == 0) {
            return is_found;
        }
    }
}
