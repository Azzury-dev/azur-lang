// Role: starts the linker, on Windows. See linker.h.
// Receives: a LinkRequest.
// Produces: the executable, which needs no other file.
//
// azur brings its own linker, ld.lld.exe, and the libraries of MinGW-w64 in lib/: the computer
// needs no C compiler. The list below is the one that gcc would give.

#include "linker.h"

#include "files.h"
#include "system.h"

#include <stdlib.h>
#include <string.h>

static void add_file(Arguments *arguments, const char *folder, const char *name) {
    char *path = format_text("%s%s", folder, name);
    arguments_add(arguments, path);
    free(path);
}

// The folders of the variable LIBRARY_PATH, as cc does on Linux.
static void add_library_folders(Arguments *arguments) {
    const char *folders = getenv("LIBRARY_PATH");
    while (folders != NULL && *folders != '\0') {
        size_t length = strcspn(folders, ";");
        if (length > 0) {
            char *option = format_text("-L%.*s", (int)length, folders);
            arguments_add(arguments, option);
            free(option);
        }
        folders += length + (folders[length] == ';');
    }
}

static void add_system_libraries(Arguments *arguments) {
    // ws2_32 to iphlpapi are for libcurl. The linker leaves out what the program does not use.
    static const char *const options[] = {
        "--start-group", "-lmingw32",  "-lgcc",      "-lgcc_eh",  "-lmingwex", "-lmsvcrt",
        "-lkernel32",    "-ladvapi32", "-lshell32",  "-luser32",  "-lws2_32",  "-lcrypt32",
        "-lbcrypt",      "-lsecur32",  "-liphlpapi", "--end-group"};
    for (size_t i = 0; i < sizeof(options) / sizeof(options[0]); i++) {
        arguments_add(arguments, options[i]);
    }
}

bool linker_run(const LinkRequest *request) {
    Arguments arguments = {0};
    add_file(&arguments, request->folder, "ld.lld.exe");
    arguments_add(&arguments, "-m");
    arguments_add(&arguments, "i386pep"); // The name of 64-bit Windows programs.
    // -Bstatic: no DLL other than those of Windows. The stack has the size that Linux gives.
    arguments_add(&arguments, "-Bstatic");
    arguments_add(&arguments, "--gc-sections");
    arguments_add(&arguments, "--strip-debug");
    arguments_add(&arguments, "--stack=8388608");
    arguments_add(&arguments, "-o");
    arguments_add(&arguments, request->output);
    add_file(&arguments, request->folder, "lib/crt2.o");
    add_file(&arguments, request->folder, "lib/crtbegin.o");
    add_file(&arguments, request->folder, "lib/manifest.o");
    add_library_folders(&arguments);
    char *libraries = format_text("-L%slib", request->folder);
    arguments_add(&arguments, libraries);
    free(libraries);
    arguments_add(&arguments, request->object);
    add_file(&arguments, request->folder, "runtime.o");
    add_file(&arguments, request->folder, "library.a");
    for (size_t i = 0; i < request->library_count; i++) {
        arguments_add(&arguments, request->libraries[i]);
    }
    add_system_libraries(&arguments);
    add_file(&arguments, request->folder, "lib/crtend.o");
    bool success = system_run_command(arguments.texts, NULL);
    arguments_free(&arguments);
    return success;
}
