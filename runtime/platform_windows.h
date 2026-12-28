// Role: what platform_windows.c and switch_windows.c share: the stack kept for the errors.
// Receives: nothing.
// Produces: nothing.

#ifndef AZUR_PLATFORM_WINDOWS_H
#define AZUR_PLATFORM_WINDOWS_H

// To call at the start of each stack. When it is full, a part of it remains for the message.
void azur_sys_reserve_stack(void);

#endif
