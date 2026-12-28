// Role: starts the linker, on Linux. See linker.h.
// Receives: a LinkRequest.
// Produces: the executable.
//
// cc knows the location of libc, which we would otherwise have to look for ourselves to
// call ld.

#include "linker.h"

#include "files.h"
#include "system.h"

#include <stdlib.h>

static void add_file(Arguments *arguments, const char *folder, const char *name) {
    char *path = format_text("%s%s", folder, name);
    arguments_add(arguments, path);
    free(path);
}

bool linker_run(const LinkRequest *request) {
    Arguments arguments = {0};
    arguments_add(&arguments, "cc");
    // Leaves out the functions of the runtime that the program does not use.
    arguments_add(&arguments, "-Wl,--gc-sections,--strip-debug");
    arguments_add(&arguments, request->object);
    add_file(&arguments, request->folder, "runtime.o");
    add_file(&arguments, request->folder, "library.a");
    arguments_add(&arguments, "-o");
    arguments_add(&arguments, request->output);
    // Only in the published archive: a libcurl that does not depend on the computer.
    char *libraries = format_text("-L%slib", request->folder);
    if (system_is_folder(libraries + 2)) {
        arguments_add(&arguments, libraries);
    }
    free(libraries);
    for (size_t i = 0; i < request->library_count; i++) {
        arguments_add(&arguments, request->libraries[i]);
    }
    bool success = system_run_command(arguments.texts, NULL);
    arguments_free(&arguments);
    return success;
}
