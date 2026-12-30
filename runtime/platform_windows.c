// Role: what a compiled Azur program asks of the system, on Windows. See platform.h.
// Receives: texts in UTF-8. The manifest linked into every program (windows/azur.manifest)
//           makes the functions of C and those of Windows ending with A use UTF-8 too.
// Produces: C values.

// Makes rand_s visible.
#define _CRT_RAND_S

#include "platform.h"

#include "platform_windows.h"

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>
#include <windows.h>

// MinGW would otherwise replace an argument such as *.txt by the names of the files.
int _dowildcard = 0;

// --- Infinite recursion ---
// When the stack is full, Windows calls handle_exception on what remains of it.

// Enough to start a thread: writing the output needs more, so the thread does it.
#define RESERVED_STACK (64 * 1024)

void azur_sys_reserve_stack(void) {
    ULONG size = RESERVED_STACK;
    SetThreadStackGuarantee(&size);
}

static void write_error(const char *text) {
    DWORD written;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, (DWORD)strlen(text), &written, NULL);
}

static void restore_terminal(void);

static DWORD WINAPI report_overflow(void *data) {
    (void)data;
    // What print has already written must not be lost. The stopped thread may hold the lock of
    // stdout, so we do not take it.
    _fflush_nolock(stdout);
    write_error(azur_rt_stack_message);
    return 0;
}

static LONG WINAPI handle_exception(EXCEPTION_POINTERS *exception) {
    if (exception->ExceptionRecord->ExceptionCode != EXCEPTION_STACK_OVERFLOW) {
        return EXCEPTION_CONTINUE_SEARCH; // Fault of a C library: the program crashes normally.
    }
    HANDLE thread = CreateThread(NULL, 0, report_overflow, NULL, 0, NULL);
    if (thread != NULL) {
        WaitForSingleObject(thread, 5000); // A blocked output must not stop us forever.
    } else {
        write_error(azur_rt_stack_message);
    }
    restore_terminal();
    TerminateProcess(GetCurrentProcess(), EXIT_FAILURE);
    return EXCEPTION_CONTINUE_SEARCH;
}

// --- Start ---

static UINT previous_code_page;

static void restore_terminal(void) {
    if (previous_code_page != 0) { // 0: no terminal.
        SetConsoleOutputCP(previous_code_page);
    }
}

// Ctrl-C stops the program without calling restore_terminal.
static BOOL WINAPI restore_after_stop(DWORD request) {
    (void)request;
    restore_terminal();
    return FALSE; // Windows then stops the program as usual.
}

// By default, C stops the program if strftime receives an unknown pattern, for example. It must
// be an ordinary failure, as on Linux.
static void ignore_parameter(const wchar_t *expression, const wchar_t *function,
                             const wchar_t *file, unsigned line, uintptr_t reserved) {
    (void)expression;
    (void)function;
    (void)file;
    (void)line;
    (void)reserved;
}

void azur_sys_start(void) {
    azur_sys_reserve_stack();
    AddVectoredExceptionHandler(1, handle_exception);
    _set_invalid_parameter_handler(ignore_parameter);
    // The same bytes as on Linux: no \r added before \n.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    previous_code_page = GetConsoleOutputCP();
    if (previous_code_page != 0 && previous_code_page != CP_UTF8) {
        SetConsoleOutputCP(CP_UTF8);
        atexit(restore_terminal);
        SetConsoleCtrlHandler(restore_after_stop, TRUE);
    }
}

// --- Texts ---

// Characters typed in a terminal, waiting to be read: fread would lose the accents.
static char *typed;
static size_t typed_length;

// Adds what the user types until Enter. Returns false at the end of the input: Ctrl-Z at the
// start of a line.
static bool read_terminal(HANDLE terminal) {
    wchar_t wide[1024];
    DWORD count = 0;
    if (!ReadConsoleW(terminal, wide, sizeof(wide) / sizeof(wide[0]) - 1, &count, NULL) ||
        count == 0 || (typed_length == 0 && wide[0] == 0x1A)) {
        return false;
    }
    // A character in two parts must not be cut.
    if (IS_HIGH_SURROGATE(wide[count - 1])) {
        DWORD more = 0;
        ReadConsoleW(terminal, wide + count, 1, &more, NULL);
        count += more;
    }
    int size = WideCharToMultiByte(CP_UTF8, 0, wide, (int)count, NULL, 0, NULL, NULL);
    char *longer = realloc(typed, typed_length + (size_t)size + 1);
    if (longer == NULL) {
        return false;
    }
    WideCharToMultiByte(CP_UTF8, 0, wide, (int)count, longer + typed_length, size, NULL, NULL);
    typed = longer;
    typed_length += (size_t)size;
    typed[typed_length] = '\0';
    return true;
}

static char *read_typed_line(HANDLE terminal, size_t *length) {
    while (typed_length == 0 || typed[typed_length - 1] != '\n') {
        if (!read_terminal(terminal)) {
            break;
        }
    }
    char *line = typed;
    *length = typed_length;
    typed = NULL;
    typed_length = 0;
    return line;
}

static char *read_stream_line(size_t *length) {
    size_t capacity = 128;
    char *line = malloc(capacity);
    int c = EOF;
    *length = 0;
    while (line != NULL && (c = _getchar_nolock()) != EOF) {
        if (*length == capacity) {
            capacity *= 2;
            char *longer = realloc(line, capacity);
            if (longer == NULL) {
                free(line);
                return NULL;
            }
            line = longer;
        }
        line[(*length)++] = (char)c;
        if (c == '\n') {
            break;
        }
    }
    if (*length == 0) {
        free(line);
        return NULL;
    }
    return line;
}

char *azur_sys_read_line(size_t *length) {
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    fflush(stdout); // A question must be visible: on Linux, C does it for a terminal.
    char *line = GetConsoleMode(input, &mode) ? read_typed_line(input, length)
                                              : read_stream_line(length);
    if (line != NULL && *length > 0 && line[*length - 1] == '\n') {
        --*length;
        if (*length > 0 && line[*length - 1] == '\r') { // The line break of Windows.
            --*length;
        }
    }
    return line;
}

const char *azur_sys_find(const char *bytes, size_t length, const char *searched,
                          size_t searched_length) {
    if (searched_length == 0) {
        return bytes;
    }
    const char *end = bytes + length;
    while ((size_t)(end - bytes) >= searched_length) {
        size_t possible = (size_t)(end - bytes) - searched_length + 1;
        const char *found = memchr(bytes, searched[0], possible);
        if (found == NULL || memcmp(found, searched, searched_length) == 0) {
            return found;
        }
        bytes = found + 1;
    }
    return NULL;
}

// --- Files ---

// The last failure of Windows, as a number of C. The names are those that Linux would give.
static int last_error(void) {
    switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_NAME:
    case ERROR_BAD_NETPATH:
        return ENOENT;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:
        return EEXIST;
    case ERROR_DIR_NOT_EMPTY:
        return ENOTEMPTY;
    case ERROR_DIRECTORY:
        return ENOTDIR;
    case ERROR_DISK_FULL:
        return ENOSPC;
    case ERROR_FILENAME_EXCED_RANGE:
        return ENAMETOOLONG;
    default:
        return EACCES;
    }
}

bool azur_sys_exists(const char *path) {
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

bool azur_sys_is_folder(const char *path) {
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

int azur_sys_create_folder(const char *path) {
    return CreateDirectoryA(path, NULL) ? 0 : last_error();
}

int azur_sys_remove(const char *path) {
    bool success = azur_sys_is_folder(path) ? RemoveDirectoryA(path) : DeleteFileA(path);
    return success ? 0 : last_error();
}

int azur_sys_list_folder(const char *path, void (*add)(void *context, const char *name),
                         void *context) {
    wchar_t pattern[4 * MAX_PATH];
    char name[3 * MAX_PATH + 1]; // Once in UTF-8.
    if (path[0] == '\0' || !azur_sys_is_folder(path)) {
        return azur_sys_exists(path) ? ENOTDIR : ENOENT;
    }
    int length = MultiByteToWideChar(CP_UTF8, 0, path, -1, pattern, 4 * MAX_PATH - 2);
    if (length == 0) {
        return ENAMETOOLONG;
    }
    wcscpy(pattern + length - 1, L"/*");
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(pattern, &entry);
    if (search == INVALID_HANDLE_VALUE) {
        return last_error();
    }
    do {
        WideCharToMultiByte(CP_UTF8, 0, entry.cFileName, -1, name, sizeof(name), NULL, NULL);
        if (strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
            add(context, name);
        }
    } while (FindNextFileW(search, &entry));
    int error = GetLastError() == ERROR_NO_MORE_FILES ? 0 : last_error();
    FindClose(search);
    return error;
}

// --- Time and random numbers ---

// Windows counts the time from January 1, 1601, in tenths of microseconds.
#define TICKS 10000000
#define SECONDS_FROM_1601 11644473600

double azur_sys_now(void) {
    FILETIME time;
    GetSystemTimePreciseAsFileTime(&time);
    int64_t ticks = (int64_t)((uint64_t)time.dwHighDateTime << 32 | time.dwLowDateTime);
    return (double)(ticks - SECONDS_FROM_1601 * TICKS) / TICKS;
}

double azur_sys_clock(void) {
    LARGE_INTEGER count;
    LARGE_INTEGER frequency;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&frequency);
    return (double)count.QuadPart / (double)frequency.QuadPart;
}

void azur_sys_sleep(double seconds) {
    // Sleep alone can be late by 15 milliseconds. Older versions of Windows do not know the flag.
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_ALL_ACCESS);
    LARGE_INTEGER due = {.QuadPart = -(int64_t)(seconds * TICKS + 0.999)}; // From now.
    if (timer != NULL && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
        WaitForSingleObject(timer, INFINITE);
    } else {
        double end = azur_sys_clock() + seconds;
        double left;
        while ((left = end - azur_sys_clock()) > 0) {
            Sleep(left < 1000000 ? (DWORD)(left * 1000 + 1) : 1000000000);
        }
    }
    if (timer != NULL) {
        CloseHandle(timer);
    }
}

// gmtime and localtime refuse the dates before 1970, not these functions of Windows.
bool azur_sys_date(int64_t seconds, bool is_utc, struct tm *date) {
    static const int days_before[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    if (seconds < -SECONDS_FROM_1601 || seconds > INT64_MAX / TICKS - SECONDS_FROM_1601) {
        return false;
    }
    uint64_t ticks = (uint64_t)(seconds + SECONDS_FROM_1601) * TICKS;
    FILETIME time = {(DWORD)ticks, (DWORD)(ticks >> 32)};
    SYSTEMTIME utc;
    SYSTEMTIME local;
    if (!FileTimeToSystemTime(&time, &utc) ||
        !SystemTimeToTzSpecificLocalTimeEx(NULL, &utc, &local)) {
        return false;
    }
    SYSTEMTIME used = is_utc ? utc : local;
    bool is_leap = (used.wYear % 4 == 0 && used.wYear % 100 != 0) || used.wYear % 400 == 0;
    *date = (struct tm){
        .tm_year = used.wYear - 1900,
        .tm_mon = used.wMonth - 1,
        .tm_mday = used.wDay,
        .tm_hour = used.wHour,
        .tm_min = used.wMinute,
        .tm_sec = used.wSecond,
        .tm_wday = used.wDayOfWeek,
        .tm_yday = days_before[used.wMonth - 1] + used.wDay - 1 + (is_leap && used.wMonth > 2),
    };
    if (!is_utc) { // For the name of the time zone: is it the summer one?
        struct tm copy = *date;
        copy.tm_isdst = -1;
        date->tm_isdst = _mktime64(&copy) != -1 ? copy.tm_isdst : 0;
    }
    return true;
}

// struct tm has no time zone here: strftime would always write the one of the computer.
size_t azur_sys_format_date(char *text, size_t size, const char *pattern, const struct tm *date,
                            bool is_utc) {
    char replaced[4096];
    size_t length = 0;
    while (is_utc && *pattern != '\0' && length < sizeof(replaced) - 6) {
        if (pattern[0] == '%' && (pattern[1] == 'z' || pattern[1] == 'Z')) {
            strcpy(replaced + length, pattern[1] == 'z' ? "+0000" : "GMT"); // As on Linux.
            length += strlen(replaced + length);
            pattern += 2;
            continue;
        }
        if (pattern[0] == '%' && pattern[1] != '\0') { // %% and the others, in one piece.
            replaced[length++] = *pattern++;
        }
        replaced[length++] = *pattern++;
    }
    replaced[length] = '\0';
    if (is_utc && *pattern != '\0') {
        return 0; // Too long.
    }
    return strftime(text, size, is_utc ? replaced : pattern, date);
}

uint64_t azur_sys_random_seed(void) {
    unsigned high = 0;
    unsigned low = 0;
    if (rand_s(&high) != 0 || rand_s(&low) != 0) {
        return (uint64_t)time(NULL);
    }
    return (uint64_t)high << 32 | low;
}

// --- Network ---

bool azur_sys_wait_socket(intptr_t socket, bool must_write, int milliseconds) {
    WSAPOLLFD descriptor = {.fd = (SOCKET)socket, .events = must_write ? POLLOUT : POLLIN};
    return WSAPoll(&descriptor, 1, milliseconds) != 0;
}

const char *azur_sys_certificates(void) {
    return NULL; // libcurl asks Windows.
}
