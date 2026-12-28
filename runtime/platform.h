// Role: what a compiled Azur program asks of the system.
// Receives: texts in UTF-8.
// Produces: C values: only the other files create Azur objects.
//
// There is one version per system, platform_linux.c and platform_windows.c: the Makefile takes the
// right one. The functions that can fail return 0, or an error number for strerror.

#ifndef AZUR_PLATFORM_H
#define AZUR_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

// To call first in main: prepares the terminal, and stops the program with
// azur_rt_stack_message when the stack is full, in a coroutine too.
void azur_sys_start(void);
extern const char azur_rt_stack_message[]; // In runtime.c, with the other messages.

// Next line of the input, without its line break, to free. NULL at the end.
char *azur_sys_read_line(size_t *length);

// Position of searched in bytes, or NULL.
const char *azur_sys_find(const char *bytes, size_t length, const char *searched,
                          size_t searched_length);

// --- Files ---

bool azur_sys_exists(const char *path);
bool azur_sys_is_folder(const char *path);
int azur_sys_create_folder(const char *path);
int azur_sys_remove(const char *path); // A file, or an empty folder.

// Calls add(context, name) for each element of the folder, in any order.
int azur_sys_list_folder(const char *path, void (*add)(void *context, const char *name),
                         void *context);

// --- Time and random numbers ---

double azur_sys_now(void);   // Seconds since January 1, 1970, UTC.
double azur_sys_clock(void); // Seconds since any moment, always the same.
void azur_sys_sleep(double seconds);

// The date in the time zone of the computer, or in UTC. Returns false if it is too far.
bool azur_sys_date(int64_t seconds, bool is_utc, struct tm *date);

// strftime, whose %z and %Z are right in UTC too.
size_t azur_sys_format_date(char *text, size_t size, const char *pattern, const struct tm *date,
                            bool is_utc);

uint64_t azur_sys_random_seed(void);

// --- Network ---

// Waits until the socket can be read, or written, at most this time. Returns false if nothing
// came.
bool azur_sys_wait_socket(intptr_t socket, bool must_write, int milliseconds);

// The file of the certificates that the system trusts. NULL if libcurl finds them by itself.
const char *azur_sys_certificates(void);

#endif
