// Role: entry point of the compiler, chains the steps.
// Receives: a command (build, run, check, fmt, --tree, --llvm) and an .azr file, or lsp. With run,
//           the rest of the command line is given to the program. Or a command for the
//           packages (init, add...), which goes to packages.c.
// Produces: depending on the command, an executable, its execution, text or the
//           formatted file.
//           Exit code 0 if all goes well, 1 on error. With run,
//           it is the program's.

#include "checker.h"
#include "codegen.h"
#include "diagnostic.h"
#include "files.h"
#include "format.h"
#include "linker.h"
#include "lsp.h"
#include "modules.h"
#include "packages.h"
#include "system.h"
#include "version.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- Paths ---

// Path of the executable: that of the source without .azr, or with .exe in its place. Returns NULL if the name does not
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
    return format_text("%s%.*s%s", system_is_absolute(source_path) ? "" : "./",
                       (int)(extension - source_path), source_path, system_program_ending);
}

// --- Temporary files ---

typedef struct {
    char *directory;
    char *object;
    char *program; // Only for azur run.
} TemporaryFiles;

// On success, the caller must call delete_temporary_files.
static bool create_temporary_files(TemporaryFiles *files) {
    const char *parent = system_temporary_folder();
    system_set_signals_delayed(true);
    char *prefix = format_text("%s/azur", parent);
    files->directory = system_create_unique_folder(prefix);
    free(prefix);
    if (files->directory == NULL) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, parent);
        system_set_signals_delayed(false);
        return false;
    }
    files->object = format_text("%s/program.o", files->directory);
    files->program = format_text("%s/program%s", files->directory, system_program_ending);
    return true;
}

static void delete_temporary_files(TemporaryFiles *files) {
    system_remove_tree(files->directory);
    free(files->object);
    free(files->program);
    free(files->directory);
    system_set_signals_delayed(false);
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

static void delete_after_start(void *files) {
    delete_temporary_files(files);
}

// Returns only on failure.
static bool run(char **arguments, Program *program) {
    TemporaryFiles files;
    if (!create_temporary_files(&files)) {
        return false;
    }
    if (codegen_write_object(program, files.object, false) &&
        link_program(program, files.object, files.program)) {
        const char *reason =
            system_run_program(files.program, arguments, delete_after_start, &files);
        diagnostic_report_tool(DIAG_CANNOT_RUN, reason);
    } else {
        delete_temporary_files(&files);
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
    Text text = format_module(module);
    bool is_same = text.length == module->length &&
                   memcmp(text.bytes, module->source, text.length) == 0;
    bool success = true;
    if (!is_same) {
        // The real file, if the author gave a link.
        char *path = system_real_path(arguments[0]);
        success = path != NULL && system_replace_file(path, text.bytes, text.length);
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
    char *library = system_compiler_folder();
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

// azur init, add, remove, install and update. Returns false if name is none of them, or if
// its arguments are wrong. success receives the result.
static bool run_package_command(int argc, char **argv, bool *success) {
    const char *name = argc >= 2 ? argv[1] : "";
    const char *argument = argc == 3 ? argv[2] : NULL;
    if (argc == 2 && strcmp(name, "init") == 0) {
        *success = packages_init();
    } else if (argc == 3 && strcmp(name, "add") == 0) {
        system_clean_path(argv[2]); // It can be a folder.
        *success = packages_add(argument);
    } else if (argc == 3 && strcmp(name, "remove") == 0) {
        *success = packages_remove(argument);
    } else if (argc == 2 && strcmp(name, "install") == 0) {
        *success = packages_install();
    } else if ((argc == 2 || argc == 3) && strcmp(name, "update") == 0) {
        *success = packages_update(argument);
    } else {
        return false;
    }
    return true;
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
    system_clean_path(argv[2]);
    bool success = compile(command, &diagnostics, argv + 2);
    diagnostics_end(&diagnostics);
    return success;
}

// azur --help and azur --version. Returns false if it is another command.
static bool run_information(int argc, char **argv) {
    bool is_help = argc == 2 && strcmp(argv[1], "--help") == 0;
    bool is_version = argc == 2 && strcmp(argv[1], "--version") == 0;
    if (is_help) {
        diagnostic_print_help();
    } else if (is_version) {
        puts("azur " AZUR_VERSION);
    }
    return is_help || is_version;
}

// Some editors always add --stdio, to say that the messages go through the standard input.
static bool is_lsp(int argc, char **argv) {
    return argc >= 2 && strcmp(argv[1], "lsp") == 0 &&
           (argc == 2 || (argc == 3 && strcmp(argv[2], "--stdio") == 0));
}

int main(int argc, char **argv) {
    system_start();
    bool success = true;
    if (is_lsp(argc, argv)) {
        success = lsp_run();
    } else if (!run_information(argc, argv) && !run_package_command(argc, argv, &success)) {
        success = run_compiler(argc, argv);
    }
    codegen_shutdown();
    // A full disk, for example, only shows up here: printf keeps the text.
    if (fflush(stdout) != 0 || ferror(stdout)) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, "standard output");
        success = false;
    }
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
