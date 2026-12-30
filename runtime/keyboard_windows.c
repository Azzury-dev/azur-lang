// Role: read the keys on Windows. See keyboard.h.
// Receives: the terminal, or a file given as input.
// Produces: the name of a key.
//
// Windows gives each key as an event, without waiting for Enter nor showing it: nothing changes in
// the terminal, so there is nothing to put back. Ctrl-C stops the program as usual.

#include "keyboard.h"

#include "platform.h"

#include <math.h>
#include <string.h>
#include <windows.h>

#define MAX_WAIT 1000000000 // In milliseconds. A longer wait is done in several times.

typedef struct {
    WORD code;
    const char *name;
} KeyCode;

// The keys that give no character.
static const KeyCode codes[] = {
    {VK_UP, "up"},         {VK_DOWN, "down"},      {VK_LEFT, "left"},    {VK_RIGHT, "right"},
    {VK_HOME, "home"},     {VK_END, "end"},        {VK_PRIOR, "page_up"}, {VK_NEXT, "page_down"},
    {VK_INSERT, "insert"}, {VK_DELETE, "delete"},  {VK_F1, "f1"},        {VK_F2, "f2"},
    {VK_F3, "f3"},         {VK_F4, "f4"},          {VK_F5, "f5"},        {VK_F6, "f6"},
    {VK_F7, "f7"},         {VK_F8, "f8"},          {VK_F9, "f9"},        {VK_F10, "f10"},
    {VK_F11, "f11"},       {VK_F12, "f12"},
};

// high keeps the first half of a character that comes in two events.
static void name_character(wchar_t character, wchar_t *high, char *key) {
    if (character < ' ' || character == 127) {
        azur_name_control(character, key);
        return;
    }
    if (IS_HIGH_SURROGATE(character)) {
        *high = character;
        return;
    }
    wchar_t wide[] = {*high, character};
    int count = IS_LOW_SURROGATE(character) ? 2 : 1;
    int length = WideCharToMultiByte(CP_UTF8, 0, wide + 2 - count, count, key, AZUR_KEY_SIZE - 1,
                                     NULL, NULL);
    key[length] = '\0';
}

// A key held while the program is busy gives a single event, with a count that we ignore: the
// program does not go on with keys that are no longer pressed.
// The key stays empty if the event is not that of a key with a name: Shift alone, a click...
static void name_event(const INPUT_RECORD *event, wchar_t *high, char *key) {
    const KEY_EVENT_RECORD *pressed = &event->Event.KeyEvent;
    if (event->EventType != KEY_EVENT) {
        return;
    }
    wchar_t character = pressed->uChar.UnicodeChar;
    // A character written with Alt and digits comes when Alt is released.
    if (character != 0 && (pressed->bKeyDown || pressed->wVirtualKeyCode == VK_MENU)) {
        name_character(character, high, key);
        return;
    }
    for (size_t i = 0; pressed->bKeyDown && i < sizeof(codes) / sizeof(codes[0]); i++) {
        if (codes[i].code == pressed->wVirtualKeyCode) {
            strcpy(key, codes[i].name);
        }
    }
}

// Returns false if nothing happens in the terminal before end, for azur_sys_clock.
static bool wait_until(HANDLE input, double end) {
    double seconds;
    do {
        seconds = end - azur_sys_clock();
        double milliseconds = seconds > 0 ? ceil(seconds * 1000) : 0;
        DWORD limit = milliseconds < MAX_WAIT ? (DWORD)milliseconds : MAX_WAIT;
        if (WaitForSingleObject(input, limit) != WAIT_TIMEOUT) {
            return true;
        }
    } while (seconds > 0);
    return false;
}

bool azur_sys_read_key(double seconds, char *key) {
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if (!GetConsoleMode(input, &mode)) {
        return azur_key_from_file(key);
    }
    double end = azur_sys_clock() + seconds;
    wchar_t high = 0;
    key[0] = '\0';
    while (key[0] == '\0') {
        if (seconds >= 0 && !wait_until(input, end)) {
            strcpy(key, AZUR_TIMEOUT);
            return true;
        }
        INPUT_RECORD event;
        DWORD count = 0;
        if (!ReadConsoleInputW(input, &event, 1, &count) || count == 0) {
            return false;
        }
        name_event(&event, &high, key);
    }
    return true;
}
