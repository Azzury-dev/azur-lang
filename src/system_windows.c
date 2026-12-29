// Role: what the compiler asks of the system, on Windows. See system.h.
// Receives: paths and command lines, in UTF-8. The manifest linked into azur.exe
//           (windows/azur.manifest) makes the functions of C and those of Windows ending with A
//           use UTF-8 too.
// Produces: their content or their result.

#include "system.h"

#include "files.h"
#include "memory.h"

#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

const char *const system_program_ending = ".exe";

// MinGW would otherwise replace an argument such as *.azr by the names of the files.
int _dowildcard = 0;

// --- Start ---

static UINT previous_code_page;

static void restore_terminal(void) {
    SetConsoleOutputCP(previous_code_page);
}

void system_start(void) {
    // The same bytes as on Linux: no \r added before \n.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    previous_code_page = GetConsoleOutputCP();
    if (previous_code_page != 0 && previous_code_page != CP_UTF8) { // 0: no terminal.
        SetConsoleOutputCP(CP_UTF8);
        atexit(restore_terminal);
    }
}

// --- Paths ---

void system_clean_path(char *path) {
    for (char *c = path; *c != '\0'; c++) {
        *c = *c == '\\' ? '/' : *c;
    }
}

char *system_compiler_folder(void) {
    char *path = allocate(32768); // The longest path of Windows.
    GetModuleFileNameA(NULL, path, 32767);
    system_clean_path(path);
    char *slash = strrchr(path, '/');
    if (slash != NULL) {
        slash[1] = '\0';
    }
    return path;
}

const char *system_temporary_folder(void) {
    static char folder[4 * MAX_PATH];
    if (GetTempPathA(sizeof(folder), folder) == 0) {
        return ".";
    }
    system_clean_path(folder);
    size_t length = strlen(folder);
    if (length > 0 && folder[length - 1] == '/') {
        folder[length - 1] = '\0';
    }
    return folder;
}

// C:/folder, or //computer/folder. /folder too: it is in the current disk.
bool system_is_absolute(const char *path) {
    bool has_letter = (path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z');
    return path[0] == '/' || path[0] == '\\' || (has_letter && path[1] == ':');
}

// The names of the devices: Windows sees them in every folder, whatever follows the point.
static bool is_device(const char *name, size_t length) {
    static const char *const devices[] = {"con", "prn", "aux", "nul", "conin$", "conout$"};
    while (length > 0 && name[length - 1] == ' ') {
        length--;
    }
    for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
        if (strlen(devices[i]) == length && _strnicmp(name, devices[i], length) == 0) {
            return true;
        }
    }
    // COM1 to COM9, or with a digit written above, which takes two bytes.
    return (length == 4 || length == 5) &&
           (_strnicmp(name, "com", 3) == 0 || _strnicmp(name, "lpt", 3) == 0) &&
           ((length == 4 && name[3] >= '0' && name[3] <= '9') || (name[3] & 0x80));
}

bool system_is_harmless(const char *path) {
    if (system_is_absolute(path) || strpbrk(path, "\\:") != NULL) {
        return false;
    }
    while (*path != '\0') {
        if (is_device(path, strcspn(path, "./"))) {
            return false;
        }
        path += strcspn(path, "/");
        path += *path == '/';
    }
    return true;
}

size_t system_root_length(const char *path) {
    if (path[0] == '/' && path[1] == '/') { // //computer/folder
        return 2;
    }
    if (path[0] != '/' && system_is_absolute(path)) { // C:/folder
        return path[2] == '/' ? 3 : 2;
    }
    return path[0] == '/';
}

// A folder, or a file that we only want to identify. To close with CloseHandle.
static HANDLE open_existing(const char *path) {
    return CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
}

char *system_real_path(const char *path) {
    HANDLE file = open_existing(path);
    if (file == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    char *real = allocate(32768);
    DWORD length = GetFinalPathNameByHandleA(file, real, 32767, FILE_NAME_NORMALIZED);
    CloseHandle(file);
    if (length == 0 || length >= 32767) {
        free(real);
        return NULL;
    }
    // Windows writes \\?\C:\folder, or \\?\UNC\computer\folder. git does not know these forms.
    const char *start = real;
    const char *computer = "";
    if (strncmp(real, "\\\\?\\UNC\\", 8) == 0) {
        start += 8;
        computer = "//";
    } else if (strncmp(real, "\\\\?\\", 4) == 0) {
        start += 4;
    }
    char *result = format_text("%s%s", computer, start);
    system_clean_path(result);
    free(real);
    return result;
}

// --- Files ---

// The attributes of path, or INVALID_FILE_ATTRIBUTES. A link is not a file nor a folder, but
// a file kept by OneDrive, which looks like one for Windows, is.
static DWORD attributes_of(const char *path, bool *is_link) {
    DWORD attributes = GetFileAttributesA(path);
    *is_link = false;
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        WIN32_FIND_DATAA found;
        HANDLE search = FindFirstFileA(path, &found);
        if (search != INVALID_HANDLE_VALUE) {
            *is_link = found.dwReserved0 == IO_REPARSE_TAG_SYMLINK ||
                       found.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
            FindClose(search);
        }
    }
    return attributes;
}

bool system_exists(const char *path) {
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

bool system_is_file(const char *path) {
    bool is_link;
    DWORD attributes = attributes_of(path, &is_link);
    return attributes != INVALID_FILE_ATTRIBUTES && !is_link &&
           !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE));
}

bool system_is_folder(const char *path) {
    bool is_link;
    DWORD attributes = attributes_of(path, &is_link);
    return attributes != INVALID_FILE_ATTRIBUTES && !is_link &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static bool identify(const char *path, BY_HANDLE_FILE_INFORMATION *information) {
    HANDLE file = open_existing(path);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool success = GetFileInformationByHandle(file, information);
    CloseHandle(file);
    return success;
}

// For the shared disks that give the number 0 to every file.
static bool has_same_path(const char *first, const char *second) {
    char *left = system_real_path(first);
    char *right = system_real_path(second);
    bool result = left != NULL && right != NULL && strcmp(left, right) == 0;
    free(left);
    free(right);
    return result;
}

bool system_is_same_file(const char *first, const char *second) {
    BY_HANDLE_FILE_INFORMATION left;
    BY_HANDLE_FILE_INFORMATION right;
    return identify(first, &left) && identify(second, &right) &&
           left.dwVolumeSerialNumber == right.dwVolumeSerialNumber &&
           left.nFileIndexHigh == right.nFileIndexHigh &&
           left.nFileIndexLow == right.nFileIndexLow &&
           (left.nFileIndexHigh != 0 || left.nFileIndexLow != 0 || has_same_path(first, second));
}

bool system_is_replaceable(const char *path) {
    return system_is_file(path) && !(GetFileAttributesA(path) & FILE_ATTRIBUTE_READONLY);
}

// An antivirus or an indexer can hold a new file for a moment: a refusal is not final.
#define TRIES 20
#define WAIT_BETWEEN_TRIES 50 // Milliseconds.

static bool must_try_again(int try) {
    DWORD error = GetLastError();
    if (try >= TRIES || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION)) {
        return false;
    }
    Sleep(WAIT_BETWEEN_TRIES);
    return true;
}

bool system_rename(const char *from, const char *to) {
    for (int try = 0;; try++) {
        if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        if (!must_try_again(try)) {
            return false;
        }
    }
}

// Adds to prefix a dash and six letters that change at each call.
static char *unique_path(const char *prefix) {
    static unsigned count;
    LARGE_INTEGER time;
    QueryPerformanceCounter(&time);
    count++;
    uint64_t number = (uint64_t)time.QuadPart * 1000003 + GetCurrentProcessId() * 7919u + count;
    char letters[7] = {0};
    for (int i = 0; i < 6; i++) {
        letters[i] = "abcdefghijklmnopqrstuvwxyz0123456789"[number % 36];
        number /= 36;
    }
    return format_text("%s-%s", prefix, letters);
}

static bool write_new_file(const char *path, const char *text, size_t length) {
    FILE *stream = fopen(path, "wbx"); // x: fails if the file exists.
    if (stream == NULL) {
        return false;
    }
    bool success = fwrite(text, 1, length, stream) == length;
    return fclose(stream) == 0 && success; // A full disk may only show up here.
}

bool system_replace_file(const char *path, const char *text, size_t length) {
    if (system_exists(path) && !system_is_replaceable(path)) {
        return false;
    }
    char *temporary = unique_path(path);
    bool success = write_new_file(temporary, text, length) && system_rename(temporary, path);
    if (!success) {
        DeleteFileA(temporary);
    }
    free(temporary);
    return success;
}

bool system_copy_permissions(const char *from, const char *to) {
    (void)from; // A file takes the permissions of its folder.
    (void)to;
    return true;
}

bool system_link(const char *path, const char *second) {
    // A disk formatted in FAT has no links.
    return CreateHardLinkA(second, path, NULL) || CopyFileA(path, second, TRUE);
}

// --- Folders ---

char *system_create_unique_folder(const char *prefix) {
    for (int try = 0; try < 100; try++) {
        char *path = unique_path(prefix);
        if (CreateDirectoryA(path, NULL)) {
            return path;
        }
        DWORD error = GetLastError();
        free(path);
        if (error != ERROR_ALREADY_EXISTS) {
            return NULL;
        }
    }
    return NULL;
}

bool system_make_folder(const char *path) {
    return CreateDirectoryA(path, NULL);
}

bool system_remove_empty_folder(const char *path) {
    return RemoveDirectoryA(path);
}

static int compare_names(const void *left, const void *right) {
    return strcmp(*(char *const *)left, *(char *const *)right);
}

char **system_list_folder(const char *path, size_t *count) {
    char *pattern = format_text("%s/*", path);
    WIN32_FIND_DATAA entry;
    HANDLE search = FindFirstFileA(pattern, &entry);
    free(pattern);
    if (search == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    size_t capacity = 16;
    char **names = allocate(capacity * sizeof(char *));
    *count = 0;
    do {
        if (strcmp(entry.cFileName, ".") == 0 || strcmp(entry.cFileName, "..") == 0) {
            continue;
        }
        if (*count == capacity) {
            char **larger = allocate(2 * capacity * sizeof(char *));
            memcpy(larger, names, capacity * sizeof(char *));
            free(names);
            names = larger;
            capacity *= 2;
        }
        names[(*count)++] = copy_start(entry.cFileName, strlen(entry.cFileName));
    } while (FindNextFileA(search, &entry));
    bool is_complete = GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(search);
    if (!is_complete) { // A forgotten file would escape the fingerprint of a package.
        for (size_t i = 0; i < *count; i++) {
            free(names[i]);
        }
        free(names);
        *count = 0;
        return NULL;
    }
    qsort(names, *count, sizeof(char *), compare_names);
    return names;
}

static bool remove_one(const char *path, bool is_folder) {
    for (int try = 0;; try++) {
        if (is_folder ? RemoveDirectoryA(path) : DeleteFileA(path)) {
            return true;
        }
        if (!must_try_again(try)) {
            return false;
        }
    }
}

bool system_remove_tree(const char *path) {
    bool is_link;
    DWORD attributes = attributes_of(path, &is_link);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
    }
    if (attributes & FILE_ATTRIBUTE_READONLY) { // Windows would refuse. git makes some.
        SetFileAttributesA(path, attributes & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    }
    bool is_directory = attributes & FILE_ATTRIBUTE_DIRECTORY;
    bool success = true;
    if (is_directory && !is_link) {
        size_t count = 0;
        char **names = system_list_folder(path, &count);
        success = names != NULL;
        for (size_t i = 0; i < count; i++) {
            char *inner = format_text("%s/%s", path, names[i]);
            success = system_remove_tree(inner) && success;
            free(inner);
            free(names[i]);
        }
        free(names);
    }
    return success && remove_one(path, is_directory);
}

struct FolderLock {
    HANDLE mutex;
};

// The mutex has the number of the folder in its name. Windows releases it if azur is killed.
FolderLock *system_lock_folder(const char *path) {
    BY_HANDLE_FILE_INFORMATION folder;
    if (!identify(path, &folder)) {
        return NULL;
    }
    char *name = format_text("Local\\azur-%lx-%lx-%lx", folder.dwVolumeSerialNumber,
                             folder.nFileIndexHigh, folder.nFileIndexLow);
    HANDLE mutex = CreateMutexA(NULL, FALSE, name);
    free(name);
    if (mutex == NULL) {
        return NULL;
    }
    DWORD result = WaitForSingleObject(mutex, INFINITE);
    if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
        CloseHandle(mutex);
        return NULL;
    }
    FolderLock *lock = allocate(sizeof(FolderLock));
    lock->mutex = mutex;
    return lock;
}

void system_unlock_folder(FolderLock *lock) {
    if (lock != NULL) {
        ReleaseMutex(lock->mutex);
        CloseHandle(lock->mutex);
        free(lock);
    }
}

// --- Ctrl-C ---
// Windows also sends Ctrl-C to the programs started by azur, which stop: azur then fails, and
// deletes its files.

#define EXIT_AFTER_CTRL_C ((int)0xC000013A) // The one that Windows gives.

static volatile LONG are_signals_delayed;
static volatile LONG has_stop_request;

// Called in another thread.
static BOOL WINAPI receive_stop_request(DWORD kind) {
    if (!are_signals_delayed) {
        return FALSE; // Windows stops azur.
    }
    has_stop_request = true;
    if (kind != CTRL_C_EVENT && kind != CTRL_BREAK_EVENT) {
        Sleep(INFINITE); // The window closes: azur has 5 seconds to finish, until we return.
    }
    return TRUE;
}

void system_set_signals_delayed(bool delayed) {
    static bool is_ready;
    if (!is_ready) {
        SetConsoleCtrlHandler(receive_stop_request, TRUE);
        is_ready = true;
    }
    are_signals_delayed = delayed;
    if (!delayed && has_stop_request) {
        exit(EXIT_AFTER_CTRL_C);
    }
}

// --- Other programs ---

// The complete path of a program. Windows would also look in the current folder, where a
// downloaded project could have put its own git.exe. The caller must free the result.
static char *find_program(const char *name) {
    if (strpbrk(name, "/\\") != NULL) {
        return copy_start(name, strlen(name));
    }
    const char *folders = getenv("PATH");
    while (folders != NULL && *folders != '\0') {
        size_t length = strcspn(folders, ";");
        const char *start = folders;
        size_t kept = length;
        if (kept >= 2 && start[0] == '"' && start[kept - 1] == '"') {
            start++;
            kept -= 2;
        }
        char *folder = copy_start(start, kept);
        char *path = format_text("%s/%s.exe", folder, name);
        bool is_found = system_is_absolute(folder) && system_exists(path);
        free(folder);
        if (is_found) {
            return path;
        }
        free(path);
        folders += length + (folders[length] == ';');
    }
    return NULL;
}

// The size of an argument once quoted, at most.
static size_t quoted_size(const char *argument) {
    return 2 * strlen(argument) + strlen("\"\" ");
}

// A Windows program receives a single text, that it cuts itself. Between quotes, the backslashes
// are ordinary, except before a quote. Returns the new end.
static char *add_quoted(char *end, const char *argument) {
    size_t backslashes = 0;
    *end++ = '"';
    for (const char *c = argument; *c != '\0'; c++) {
        if (*c == '"') { // Twice those that come before, and one for the quote.
            memset(end, '\\', backslashes + 1);
            end += backslashes + 1;
        }
        backslashes = *c == '\\' ? backslashes + 1 : 0;
        *end++ = *c;
    }
    memset(end, '\\', backslashes);
    end += backslashes;
    *end++ = '"';
    *end++ = ' ';
    return end;
}

static char *command_line(char *const *arguments) {
    size_t size = 1;
    for (size_t i = 0; arguments[i] != NULL; i++) {
        size += quoted_size(arguments[i]);
    }
    char *line = allocate(size); // Filled with zeros.
    char *end = line;
    for (size_t i = 0; arguments[i] != NULL; i++) {
        end = add_quoted(end, arguments[i]);
    }
    return line;
}

// The program stops with azur, even if azur is killed. NULL on failure, which is not serious.
static HANDLE create_job(void) {
    HANDLE job = CreateJobObjectA(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    // A program can start others that outlive it, as on Linux.
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if (job != NULL) {
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits,
                                sizeof(limits));
    }
    return job;
}

// Starts the program at path. output replaces its standard output, unless it is NULL. Returns
// false on failure.
static bool start_program(const char *path, char *const *arguments, HANDLE output,
                          HANDLE *process) {
    STARTUPINFOA start = {.cb = sizeof(start)};
    PROCESS_INFORMATION information;
    if (output != NULL) {
        start.dwFlags = STARTF_USESTDHANDLES;
        start.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        start.hStdOutput = output;
        start.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    }
    char *line = command_line(arguments);
    fflush(stdout); // The texts must come out in the right order.
    bool success = CreateProcessA(path, line, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL,
                                  &start, &information);
    free(line);
    if (!success) {
        return false;
    }
    HANDLE job = create_job(); // Never closed: Windows does it when azur stops.
    if (job != NULL) {
        AssignProcessToJobObject(job, information.hProcess);
    }
    ResumeThread(information.hThread);
    CloseHandle(information.hThread);
    *process = information.hProcess;
    return true;
}

static DWORD wait_for(HANDLE process) {
    DWORD code = EXIT_FAILURE;
    WaitForSingleObject(process, INFINITE);
    GetExitCodeProcess(process, &code);
    CloseHandle(process);
    return code;
}

bool system_run_command(char *const *arguments, char **output) {
    HANDLE reading = NULL;
    HANDLE writing = NULL;
    HANDLE process;
    if (output != NULL) {
        *output = NULL;
        if (!CreatePipe(&reading, &writing, NULL, 0)) {
            return false;
        }
        SetHandleInformation(writing, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    }
    char *path = find_program(arguments[0]);
    bool is_started = path != NULL && start_program(path, arguments, writing, &process);
    free(path);
    if (output != NULL) {
        CloseHandle(writing);
        FILE *stream = _fdopen(_open_osfhandle((intptr_t)reading, _O_RDONLY), "rb");
        *output = stream != NULL ? read_stream(stream, NULL) : NULL;
        if (stream != NULL) {
            fclose(stream);
        }
    }
    return is_started && wait_for(process) == 0 && (output == NULL || *output != NULL);
}

// Windows cannot delete a program that runs, nor put it in place of azur: azur waits for its
// end.
const char *system_run_program(const char *path, char **arguments,
                               void (*delete_files)(void *context), void *context) {
    HANDLE process;
    if (has_stop_request) { // During the compilation.
        delete_files(context);
        exit(EXIT_AFTER_CTRL_C);
    }
    if (!start_program(path, arguments, NULL, &process)) {
        delete_files(context);
        return "Windows refused to start it";
    }
    DWORD code = wait_for(process);
    has_stop_request = false; // Ctrl-C was for the program, which decided what to do.
    delete_files(context);
    exit((int)code);
}

void system_set_variable(const char *name, const char *value) {
    _putenv_s(name, value);
}

void system_unset_variable(const char *name) {
    _putenv_s(name, "");
}

// --- Texts ---

// Windows has no stream in memory: a temporary file, that it deletes when it is closed. A text
// that is not complete could replace azur.toml: better to stop.
static void check_text(bool is_complete) {
    if (!is_complete) {
        fputs("azur: cannot write in the temporary folder\n", stderr);
        exit(EXIT_FAILURE);
    }
}

void system_open_text(TextStream *text) {
    text->text = NULL;
    text->length = 0;
    text->stream = tmpfile();
    check_text(text->stream != NULL);
}

void system_flush_text(TextStream *text) {
    check_text(fflush(text->stream) == 0 && !ferror(text->stream));
    long end = ftell(text->stream);
    free(text->text);
    rewind(text->stream);
    text->text = read_stream(text->stream, &text->length);
    fseek(text->stream, end, SEEK_SET);
    check_text(text->text != NULL && text->length == (size_t)end);
}

void system_close_text(TextStream *text) {
    system_flush_text(text);
    fclose(text->stream);
    text->stream = NULL;
}
