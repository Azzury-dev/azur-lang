// Role: entry point of the compiler, chains the steps and runs the linker.
// Receives: a command (build, run, check, fmt, --tree, --llvm) and an .azr file. With run,
//           the rest of the command line is given to the program.
// Produces: depending on the command, an executable, its execution, text or the
//           formatted file.
//           Exit code 0 if all goes well, 1 on error. With run,
//           it is the program's.

// Makes visible the Linux system functions: fork, execvp, mkdtemp, realpath...
#define _XOPEN_SOURCE 700

#include "checker.h"
#include "codegen.h"
#include "diagnostic.h"
#include "format.h"
#include "memory.h"
#include "modules.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

// --- Paths ---

// Joins two strings. The caller must free the result.
static char *join(const char *first, const char *second) {
    size_t size = strlen(first) + strlen(second) + 1;
    char *result = malloc(size);
    if (result == NULL) {
        diagnostic_report_tool(DIAG_OUT_OF_MEMORY, NULL);
        exit(EXIT_FAILURE);
    }
    snprintf(result, size, "%s%s", first, second);
    return result;
}

// Path of the executable: that of the source without .azr. Returns NULL if the name does not
// end with .azr, because the executable would then overwrite the source.
static char *output_path(const char *source_path) {
    const char *slash = strrchr(source_path, '/');
    const char *name = slash != NULL ? slash + 1 : source_path;
    const char *extension = strrchr(name, '.');
    if (extension == NULL || extension == name || strcmp(extension, ".azr") != 0) {
        diagnostic_report_tool(DIAG_WRONG_EXTENSION, source_path);
        return NULL;
    }

    // ./ in front of a relative path: cc would take a name that starts with - or @
    // for an option.
    char *path = join(source_path[0] == '/' ? "" : "./", source_path);
    path[strlen(path) - strlen(".azr")] = '\0';
    return path;
}

// Path of a file stored beside the compiler, or of its folder if name is empty. The caller
// must free the result.
static char *path_beside_compiler(const char *name) {
    char compiler[PATH_MAX];
    ssize_t length = readlink("/proc/self/exe", compiler, sizeof(compiler) - 1);
    compiler[length > 0 ? length : 0] = '\0';

    char *slash = strrchr(compiler, '/');
    if (slash != NULL) {
        slash[1] = '\0';
    }
    return join(compiler, name);
}

// --- Temporary files ---

typedef struct {
    char *directory;
    char *object;
    char *program; // Only for azur run.
} TemporaryFiles;

// Delays Ctrl-C and the other stop requests as long as temporary files
// exist. The stop happens just after they are deleted.
static void set_signals_delayed(bool delayed) {
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGHUP);
    sigprocmask(delayed ? SIG_BLOCK : SIG_UNBLOCK, &signals, NULL);
}

// On success, the caller must call delete_temporary_files.
static bool create_temporary_files(TemporaryFiles *files) {
    const char *parent = getenv("TMPDIR");
    if (parent == NULL || parent[0] == '\0') {
        parent = "/tmp";
    }

    set_signals_delayed(true);
    files->directory = join(parent, "/azur-XXXXXX");
    if (mkdtemp(files->directory) == NULL) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, files->directory);
        free(files->directory);
        set_signals_delayed(false);
        return false;
    }
    files->object = join(files->directory, "/program.o");
    files->program = join(files->directory, "/program");
    return true;
}

static void delete_temporary_files(TemporaryFiles *files) {
    // A file that was not created gives a harmless error.
    unlink(files->object);
    unlink(files->program);
    rmdir(files->directory);
    free(files->object);
    free(files->program);
    free(files->directory);
    set_signals_delayed(false);
}

// --- Linker ---

// Runs a command without going through a shell: spaces and special
// characters in the arguments therefore have no effect. Returns true if it succeeds.
static bool run_command(char **arguments) {
    pid_t child = fork();
    if (child == 0) {
        set_signals_delayed(false); // Ctrl-C must be able to stop the linker.
        execvp(arguments[0], arguments);
        _exit(127); // Only if the command does not exist.
    }
    if (child < 0) {
        return false;
    }

    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            return false;
        }
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// The functions of the library "azur" are in runtime.o, already given to the linker.
static bool needs_option(const Function *function) {
    const char *runtime = "\"azur\"";
    return ast_is_extern(function) && (!function->module->is_library || function->is_called) &&
           !(function->library.length == strlen(runtime) &&
             memcmp(function->library.start, runtime, strlen(runtime)) == 0);
}

static size_t count_options(const Program *program) {
    size_t count = 0;
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        for (const Function *function = module->functions; function != NULL;
             function = function->next) {
            count += needs_option(function) ? 1 : 0;
        }
    }
    return count;
}

// The caller must free the result, for example -lm.
static char *library_option(Token library) {
    char *option = allocate(strlen("-l") + library.length + 1);
    memcpy(option, "-l", strlen("-l"));
    // The checker only accepts names without escapes.
    decode_string(library, option + strlen("-l"));
    return option;
}

// One option per extern function. The same library can therefore come back, which has no
// effect.
static void add_libraries(const Program *program, char **arguments) {
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        for (const Function *function = module->functions; function != NULL;
             function = function->next) {
            if (needs_option(function)) {
                *arguments = library_option(function->library);
                arguments++;
            }
        }
    }
}

// Assembles the program and the runtime. cc knows the location of libc,
// which we would otherwise have to look for ourselves to call ld.
static bool link_program(const Program *program, char *object, char *output) {
    char *runtime = path_beside_compiler("runtime.o");
    char *library = path_beside_compiler("library.o");
    // Leaves out the functions of the runtime that the program does not use.
    char *start[] = {"cc", "-Wl,--gc-sections,--strip-debug", object, runtime, library,
                     "-o", output};
    size_t start_count = sizeof(start) / sizeof(start[0]);
    size_t count = start_count + count_options(program);
    char **arguments = allocate((count + 1) * sizeof(char *)); // The last one stays NULL.
    memcpy(arguments, start, sizeof(start));
    add_libraries(program, arguments + start_count);

    bool success = run_command(arguments);
    if (!success) {
        diagnostic_report_tool(DIAG_LINKER_FAILED, NULL);
    }
    for (size_t i = start_count; i < count; i++) {
        free(arguments[i]);
    }
    free(arguments);
    free(library);
    free(runtime);
    return success;
}

// --- Replacing a file ---

static bool write_all(int descriptor, const FormattedText *text) {
    FILE *stream = fdopen(descriptor, "wb");
    if (stream == NULL) {
        close(descriptor);
        return false;
    }
    bool success = fwrite(text->bytes, 1, text->length, stream) == text->length;
    return fclose(stream) == 0 && success; // A full disk may only show up here.
}

// Writes a neighboring file first, which then takes the place of path: if the writing
// fails, the author's source is intact. path must not be a link.
static bool replace_file(const char *path, const FormattedText *text) {
    struct stat status;
    if (stat(path, &status) != 0 || access(path, W_OK) != 0) {
        return false;
    }
    char *temporary = join(path, "-XXXXXX");
    set_signals_delayed(true);
    int descriptor = mkstemp(temporary);
    bool success = false;
    if (descriptor >= 0) {
        success = fchmod(descriptor, status.st_mode) == 0; // Same permissions as before.
        success = write_all(descriptor, text) && success && rename(temporary, path) == 0;
        if (!success) {
            unlink(temporary);
        }
    }
    set_signals_delayed(false);
    free(temporary);
    return success;
}

// --- Commands ---

static bool build(char **arguments, Program *program) {
    char *output = output_path(arguments[0]);
    if (output == NULL) {
        return false;
    }

    TemporaryFiles files;
    bool success = false;
    if (create_temporary_files(&files)) {
        bool release = arguments[1] != NULL; // run_compiler only accepts --release.
        success = codegen_write_object(program, files.object, release) &&
                  link_program(program, files.object, output);
        delete_temporary_files(&files);
    }
    free(output);
    return success;
}

// Replaces azur with the compiled program: its exit code, its input and
// Ctrl-C therefore work as if it had been launched by hand. Returns only
// on failure.
static bool run(char **arguments, Program *program) {
    TemporaryFiles files;
    if (!create_temporary_files(&files)) {
        return false;
    }

    // Once open, the program can be launched even if its file is
    // deleted: nothing stays on disk, whatever happens afterwards.
    int descriptor = -1;
    int reason = 0; // Copy of errno, which the following calls overwrite.
    bool compiled = codegen_write_object(program, files.object, false) &&
                    link_program(program, files.object, files.program);
    if (compiled) {
        descriptor = open(files.program, O_RDONLY | O_CLOEXEC);
        reason = errno;
    }
    delete_temporary_files(&files);

    if (compiled) {
        extern char **environ;
        if (descriptor >= 0) {
            fexecve(descriptor, arguments, environ);
            reason = errno;
            close(descriptor);
        }
        diagnostic_report_tool(DIAG_CANNOT_RUN, strerror(reason));
    }
    return false;
}

static bool show_tree(char **arguments, Program *program) {
    (void)arguments;
    ast_print_module(ast_main_module(program), stdout);
    return true;
}

static bool show_llvm(char **arguments, Program *program) {
    (void)arguments;
    return codegen_print_llvm(program);
}

static bool check(char **arguments, Program *program) {
    (void)arguments; // Nothing more to do: the program is already checked.
    (void)program;
    return true;
}

static bool format(char **arguments, Program *program) {
    const Module *module = ast_main_module(program);
    FormattedText text = format_module(module);
    bool is_same = text.length == module->length &&
                   memcmp(text.bytes, module->source, text.length) == 0;
    bool success = true;
    if (!is_same) {
        // The real file, if the author gave a link.
        char *path = realpath(arguments[0], NULL);
        success = path != NULL && replace_file(path, &text);
        free(path);
    }
    if (!success) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, arguments[0]);
    }
    free(text.bytes);
    return success;
}

typedef struct {
    const char *name;
    bool needs_check; // --tree goes without it: it is used to understand an error.
    // arguments: the source path, then the rest of the command line and NULL.
    bool (*execute)(char **arguments, Program *program);
} Command;

static const Command commands[] = {
    {"build", true, build},
    {"run", true, run},
    {"check", true, check},
    {"fmt", false, format},
    {"--tree", false, show_tree},
    {"--llvm", true, show_llvm},
};

static const Command *find_command(const char *name) {
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        if (strcmp(commands[i].name, name) == 0) {
            return &commands[i];
        }
    }
    return NULL;
}

static bool load(const Command *command, Diagnostics *diagnostics, Program *program,
                 const char *path) {
    if (command->execute == format) { // A missing import must not stop it.
        return modules_load_alone(diagnostics, program, path);
    }
    char *library = path_beside_compiler("");
    bool success = modules_load(diagnostics, program, library, path);
    free(library);
    return success;
}

static bool compile(const Command *command, Diagnostics *diagnostics, char **arguments) {
    Program program = {0};
    bool success = load(command, diagnostics, &program, arguments[0]) &&
                   (!command->needs_check || checker_check(diagnostics, &program,
                                                          command->execute != check)) &&
                   command->execute(arguments, &program);
    ast_free_program(&program);
    return success;
}

static bool run_compiler(int argc, char **argv) {
    const Command *command = argc >= 3 ? find_command(argv[1]) : NULL;
    // Last: --json with check, --release with build.
    const char *option = argc == 4 ? argv[3] : "";
    bool json = strcmp(option, "--json") == 0 && command != NULL &&
                command->execute == check;
    bool release = strcmp(option, "--release") == 0 && command != NULL &&
                   command->execute == build;
    if (command == NULL ||
        (argc != 3 && !json && !release && command->execute != run)) {
        diagnostic_report_tool(DIAG_USAGE, NULL);
        return false;
    }

    Diagnostics diagnostics = {.json = json};
    diagnostics_begin(&diagnostics);
    bool success = compile(command, &diagnostics, argv + 2);
    diagnostics_end(&diagnostics);
    return success;
}

int main(int argc, char **argv) {
    bool success = run_compiler(argc, argv);
    codegen_shutdown();
    // A full disk, for example, only shows up here: printf keeps the text.
    if (fflush(stdout) != 0 || ferror(stdout)) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, "standard output");
        success = false;
    }
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
