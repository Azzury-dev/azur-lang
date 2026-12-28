// Role: assembles an executable. See linker.h.
// Receives: the object file of a program, and the program, for its C libraries.
// Produces: the executable, with the help of linker_linux.c or linker_windows.c.

#include "linker.h"

#include "diagnostic.h"
#include "files.h"
#include "lexer.h"
#include "memory.h"
#include "system.h"

#include <stdlib.h>
#include <string.h>

void arguments_add(Arguments *arguments, const char *text) {
    char **larger = allocate((arguments->count + 2) * sizeof(char *)); // The last stays NULL.
    if (arguments->count > 0) {
        memcpy(larger, arguments->texts, arguments->count * sizeof(char *));
    }
    larger[arguments->count] = copy_start(text, strlen(text));
    free(arguments->texts);
    arguments->texts = larger;
    arguments->count++;
}

void arguments_free(Arguments *arguments) {
    for (size_t i = 0; i < arguments->count; i++) {
        free(arguments->texts[i]);
    }
    free(arguments->texts);
}

// The functions of the library "azur" are in runtime.o, already given to the linker.
static bool needs_option(const Function *function) {
    const char *runtime = "\"azur\"";
    return ast_is_extern(function) && (!function->module->is_library || function->is_called) &&
           !(function->library.length == strlen(runtime) &&
             memcmp(function->library.start, runtime, strlen(runtime)) == 0);
}

// For example -lm.
static void add_library(Arguments *options, Token library) {
    char *option = allocate(strlen("-l") + library.length + 1);
    memcpy(option, "-l", strlen("-l"));
    // The checker only accepts names without escapes.
    decode_string(library, option + strlen("-l"));
    arguments_add(options, option);
    free(option);
}

// One option per extern function. The same library can therefore come back, which has no
// effect.
static void add_libraries(const Program *program, Arguments *options) {
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        for (const Function *function = module->functions; function != NULL;
             function = function->next) {
            if (needs_option(function)) {
                add_library(options, function->library);
            }
        }
    }
}

bool link_program(const Program *program, const char *object, const char *output) {
    Arguments libraries = {0};
    add_libraries(program, &libraries);
    char *folder = system_compiler_folder();
    LinkRequest request = {object, folder, output, libraries.texts, libraries.count};
    bool success = linker_run(&request);
    if (!success) {
        diagnostic_report_tool(DIAG_LINKER_FAILED, NULL);
    }
    free(folder);
    arguments_free(&libraries);
    return success;
}
