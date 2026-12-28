// Role: what platform_linux.c and switch_linux.c share: where the current stack ends.
// Receives: nothing.
// Produces: nothing.

#ifndef AZUR_PLATFORM_LINUX_H
#define AZUR_PLATFORM_LINUX_H

#include <stddef.h>

// Start of the stack of the current coroutine, where it must not write. NULL outside of any
// coroutine.
#define AZUR_GUARD_SIZE ((size_t)64 * 1024)
extern char *azur_sys_stack_guard;

#endif
