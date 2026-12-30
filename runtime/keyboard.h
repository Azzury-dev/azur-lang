// Role: reading one key, for std/terminal.
// Receives: what the user types, or a file given as input.
// Produces: the name of the key: its character in UTF-8, or a word such as "enter" or "up".
//
// keyboard.c gives the names. keyboard_linux.c and keyboard_windows.c ask the system for the keys.

#ifndef AZUR_KEYBOARD_H
#define AZUR_KEYBOARD_H

#include <stdbool.h>

// Enough for each name, such as "page_down", and for a character in UTF-8.
#define AZUR_KEY_SIZE 16

#define AZUR_NO_BYTE (-1)
#define AZUR_TOO_LATE (-2)

// Next byte of the input, AZUR_NO_BYTE at its end, or AZUR_TOO_LATE if none came in time. is_rest: the key has already started, so if
// nothing follows at once, this is also its end.
typedef int ReadByte(void *context, bool is_rest);

// The name given if no key came in time. No key has it.
#define AZUR_TIMEOUT "timeout"

// Waits for a key that has a name, at most this time, or without limit if seconds is negative.
// Returns false at the end of the input. One version per system.
bool azur_sys_read_key(double seconds, char *key);

// The same from bytes: a terminal of Linux writes "\x1b[A" for the up arrow, and so can a file.
bool azur_key_from_bytes(ReadByte *read_byte, void *context, char *key);

// The same when the input is not a terminal. It never waits long: there is no limit of time.
bool azur_key_from_file(char *key);

// Names a character before the space, or 127: "enter", "ctrl+a"... Empty if it has no name.
void azur_name_control(int character, char *key);

#endif
