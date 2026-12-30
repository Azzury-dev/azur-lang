// Role: what the Linux files of the runtime share: where the current stack ends, and the state
//       of the terminal.
// Receives: nothing.
// Produces: nothing.

#ifndef AZUR_PLATFORM_LINUX_H
#define AZUR_PLATFORM_LINUX_H

#include <stddef.h>

// Start of the stack of the current coroutine, where it must not write. NULL outside of any
// coroutine.
#define AZUR_GUARD_SIZE ((size_t)64 * 1024)
extern char *azur_sys_stack_guard;

// Puts the terminal back as the user had it. NULL if std/terminal has not changed it: most
// programs then do not contain this function.
extern void (*azur_sys_put_terminal_back)(void);

#endif
