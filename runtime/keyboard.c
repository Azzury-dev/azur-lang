// Role: name the keys, for std/terminal.
// Receives: the bytes that a key gives.
// Produces: its name, the same on Linux and on Windows. See keyboard.h.

#include "keyboard.h"

#include "runtime.h"

#include <stdio.h>
#include <string.h>

#define ESCAPE 27

typedef struct {
    int code;
    const char *name;
} KeyName;

// The empty name if the code is not in the table, which ends with a code 0.
static void find_name(const KeyName *names, int code, char *key) {
    while (names->code != 0 && names->code != code) {
        names++;
    }
    strcpy(key, names->name);
}

void azur_name_control(int character, char *key) {
    static const KeyName names[] = {{'\t', "tab"},       {'\n', "enter"},    {'\r', "enter"},
                                    {'\b', "backspace"}, {127, "backspace"}, {ESCAPE, "escape"},
                                    {0, ""}};
    find_name(names, character, key);
    if (key[0] == '\0' && character >= 1 && character <= 26) {
        snprintf(key, AZUR_KEY_SIZE, "ctrl+%c", 'a' + character - 1);
    }
}

// --- Keys without a character ---
// A terminal writes ESC [ numbers letter, ESC [ number ~, or ESC O letter. The numbers also tell
// if Shift or Ctrl is held: they are ignored.

static void name_letter(int letter, char *key) {
    static const KeyName names[] = {{'A', "up"},  {'B', "down"}, {'C', "right"}, {'D', "left"},
                                    {'H', "home"}, {'F', "end"},  {'Z', "tab"},   {'P', "f1"},
                                    {'Q', "f2"},  {'R', "f3"},   {'S', "f4"},    {0, ""}};
    find_name(names, letter, key);
}

static void name_number(int number, char *key) {
    static const KeyName names[] = {
        {1, "home"},       {2, "insert"}, {3, "delete"}, {4, "end"},  {5, "page_up"},
        {6, "page_down"},  {7, "home"},   {8, "end"},    {11, "f1"},  {12, "f2"},
        {13, "f3"},        {14, "f4"},    {15, "f5"},    {17, "f6"},  {18, "f7"},
        {19, "f8"},        {20, "f9"},    {21, "f10"},   {23, "f11"}, {24, "f12"},
        {0, ""}};
    find_name(names, number, key);
}

// What follows ESC [. The key stays empty if it is not known.
static void read_sequence(ReadByte *read_byte, void *context, char *key) {
    int number = 0;
    bool is_first = true; // Only the first number names the key.
    int byte;
    while ((byte = read_byte(context, true)) >= ' ' && byte < '@') {
        is_first = is_first && byte >= '0' && byte <= '9' && number < 100;
        number = is_first ? 10 * number + byte - '0' : number;
    }
    if (byte == '~') {
        name_number(number, key);
    } else if (byte == '[') { // F1 to F5 without a graphical interface: ESC [ [ A
        int letter = read_byte(context, true);
        if (letter >= 'A' && letter <= 'E') {
            snprintf(key, AZUR_KEY_SIZE, "f%d", letter - 'A' + 1);
        }
    } else {
        name_letter(byte, key);
    }
}

// --- Characters ---

// Reads the rest of a character in UTF-8, whose first byte says the length.
static void read_character(ReadByte *read_byte, void *context, int first, char *key) {
    int length = first < 0x80 ? 1 : first < 0xC0 ? 0 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
    for (int i = 0; i < length; i++) {
        int byte = i == 0 ? first : read_byte(context, true);
        if (byte == AZUR_NO_BYTE || (i > 0 && (byte & 0xC0) != 0x80)) {
            key[0] = '\0'; // Not UTF-8: we skip it.
            return;
        }
        key[i] = (char)byte;
        key[i + 1] = '\0';
    }
}

bool azur_key_from_bytes(ReadByte *read_byte, void *context, char *key) {
    key[0] = '\0';
    while (key[0] == '\0') {
        int byte = read_byte(context, false);
        if (byte == AZUR_NO_BYTE) {
            return false;
        }
        if (byte == AZUR_TOO_LATE) {
            strcpy(key, AZUR_TIMEOUT);
            return true;
        }
        if (byte == ESCAPE) {
            do { // Alt and an arrow can give two ESC.
                byte = read_byte(context, true);
            } while (byte == ESCAPE);
            if (byte == AZUR_NO_BYTE) { // Alone.
                azur_name_control(ESCAPE, key);
                continue;
            }
            if (byte == '[') {
                read_sequence(read_byte, context, key);
                continue;
            }
            if (byte == 'O') {
                name_letter(read_byte(context, true), key);
                continue;
            }
            // Alt and another key: we give the other one.
        }
        if (byte < ' ' || byte == 127) {
            azur_name_control(byte, key);
        } else {
            read_character(read_byte, context, byte, key);
        }
    }
    return true;
}

static int read_file_byte(void *context, bool is_rest) {
    (void)context;
    (void)is_rest;
    int byte = getchar(); // Shares what read_line has already read in advance.
    if (byte == '\r') {   // The line break of Windows is a single Enter.
        int next = getchar();
        if (next == '\n') {
            return next;
        }
        ungetc(next, stdin); // Does nothing at the end.
    }
    return byte != EOF ? byte : AZUR_NO_BYTE;
}

bool azur_key_from_file(char *key) {
    return azur_key_from_bytes(read_file_byte, NULL, key);
}

// NULL at the end of the input. A negative number of seconds: no limit.
String *azur_rt_read_key(double seconds) {
    char key[AZUR_KEY_SIZE];
    fflush(stdout); // The question must be visible.
    return azur_sys_read_key(seconds, key) ? azur_rt_copy_bytes(key, strlen(key)) : NULL;
}
