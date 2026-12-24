// Rôle : point d'entrée du compilateur, enchaîne les étapes et lance le linker.
// Reçoit : une commande (build, run, check, fmt, --tree, --llvm) et un fichier .azr. Avec run,
//          la suite de la ligne de commande est donnée au programme.
// Produit : selon la commande, un exécutable, son exécution, du texte ou le
//           fichier mis en forme.
//           Code de sortie 0 si tout va bien, 1 en cas d'erreur. Avec run,
//           c'est celui du programme.

// Rend visibles les fonctions système de Linux : fork, execvp, mkdtemp, realpath...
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

// --- Chemins ---

// Colle deux textes. L'appelant doit libérer le résultat.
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

// Chemin de l'exécutable : celui du source sans .azr. Renvoie NULL si le nom ne
// finit pas par .azr, car l'exécutable écraserait alors le source.
static char *output_path(const char *source_path) {
    const char *slash = strrchr(source_path, '/');
    const char *name = slash != NULL ? slash + 1 : source_path;
    const char *extension = strrchr(name, '.');
    if (extension == NULL || extension == name || strcmp(extension, ".azr") != 0) {
        diagnostic_report_tool(DIAG_WRONG_EXTENSION, source_path);
        return NULL;
    }

    // ./ devant un chemin relatif : cc prendrait un nom qui commence par - ou @
    // pour une option.
    char *path = join(source_path[0] == '/' ? "" : "./", source_path);
    path[strlen(path) - strlen(".azr")] = '\0';
    return path;
}

// Chemin d'un fichier rangé à côté du compilateur : runtime.o ou prelude.azr. L'appelant
// doit libérer le résultat.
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

// --- Fichiers temporaires ---

typedef struct {
    char *directory;
    char *object;
    char *program; // Seulement pour azur run.
} TemporaryFiles;

// Retarde Ctrl-C et les autres demandes d'arrêt tant que des fichiers
// temporaires existent. L'arrêt a lieu juste après leur suppression.
static void set_signals_delayed(bool delayed) {
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGHUP);
    sigprocmask(delayed ? SIG_BLOCK : SIG_UNBLOCK, &signals, NULL);
}

// En cas de succès, l'appelant doit appeler delete_temporary_files.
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
    // Un fichier qui n'a pas été créé donne une erreur sans conséquence.
    unlink(files->object);
    unlink(files->program);
    rmdir(files->directory);
    free(files->object);
    free(files->program);
    free(files->directory);
    set_signals_delayed(false);
}

// --- Linker ---

// Lance une commande sans passer par un shell : les espaces et les caractères
// spéciaux des arguments n'ont donc aucun effet. Renvoie true si elle réussit.
static bool run_command(char **arguments) {
    pid_t child = fork();
    if (child == 0) {
        set_signals_delayed(false); // Ctrl-C doit pouvoir arrêter le linker.
        execvp(arguments[0], arguments);
        _exit(127); // Seulement si la commande n'existe pas.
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

// Les fonctions extern du prélude sont dans runtime.o, déjà donné au linker.
static size_t count_externs(const Program *program) {
    size_t count = 0;
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        for (const Function *function = module->functions; function != NULL;
             function = function->next) {
            count += ast_is_extern(function) && !module->is_prelude ? 1 : 0;
        }
    }
    return count;
}

// L'appelant doit libérer le résultat, par exemple -lm.
static char *library_option(Token library) {
    char *option = allocate(strlen("-l") + library.length + 1);
    memcpy(option, "-l", strlen("-l"));
    // Le vérificateur n'accepte que des noms sans échappement.
    decode_string(library, option + strlen("-l"));
    return option;
}

// Une option par fonction extern. La même bibliothèque peut donc revenir, ce qui est sans
// effet.
static void add_libraries(const Program *program, char **arguments) {
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        for (const Function *function = module->functions; function != NULL;
             function = function->next) {
            if (ast_is_extern(function) && !module->is_prelude) {
                *arguments = library_option(function->library);
                arguments++;
            }
        }
    }
}

// Assemble le programme et le runtime. cc connaît l'emplacement de la libc,
// qu'il faudrait sinon chercher nous-mêmes pour appeler ld.
static bool link_program(const Program *program, char *object, char *output) {
    char *runtime = path_beside_compiler("runtime.o");
    char *start[] = {"cc", object, runtime, "-o", output};
    size_t start_count = sizeof(start) / sizeof(start[0]);
    size_t count = start_count + count_externs(program);
    char **arguments = allocate((count + 1) * sizeof(char *)); // Le dernier reste NULL.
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
    free(runtime);
    return success;
}

// --- Remplacement d'un fichier ---

static bool write_all(int descriptor, const FormattedText *text) {
    FILE *stream = fdopen(descriptor, "wb");
    if (stream == NULL) {
        close(descriptor);
        return false;
    }
    bool success = fwrite(text->bytes, 1, text->length, stream) == text->length;
    return fclose(stream) == 0 && success; // Un disque plein peut n'apparaître qu'ici.
}

// Écrit d'abord un fichier voisin, qui prend ensuite la place de path : si l'écriture
// échoue, le source de l'auteur est intact. path ne doit pas être un lien.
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
        success = fchmod(descriptor, status.st_mode) == 0; // Mêmes droits qu'avant.
        success = write_all(descriptor, text) && success && rename(temporary, path) == 0;
        if (!success) {
            unlink(temporary);
        }
    }
    set_signals_delayed(false);
    free(temporary);
    return success;
}

// --- Commandes ---

static bool build(char **arguments, Program *program) {
    char *output = output_path(arguments[0]);
    if (output == NULL) {
        return false;
    }

    TemporaryFiles files;
    bool success = false;
    if (create_temporary_files(&files)) {
        bool release = arguments[1] != NULL; // run_compiler n'accepte que --release.
        success = codegen_write_object(program, files.object, release) &&
                  link_program(program, files.object, output);
        delete_temporary_files(&files);
    }
    free(output);
    return success;
}

// Remplace azur par le programme compilé : son code de sortie, ses entrées et
// Ctrl-C fonctionnent donc comme si on l'avait lancé soi-même. Ne revient qu'en
// cas d'échec.
static bool run(char **arguments, Program *program) {
    TemporaryFiles files;
    if (!create_temporary_files(&files)) {
        return false;
    }

    // Une fois ouvert, le programme peut être lancé même si son fichier est
    // supprimé : rien ne reste sur le disque, quoi qu'il arrive ensuite.
    int descriptor = -1;
    int reason = 0; // Copie de errno, que les appels suivants écrasent.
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
    (void)arguments; // Rien de plus à faire : le programme est déjà vérifié.
    (void)program;
    return true;
}

static bool format(char **arguments, Program *program) {
    const Module *module = ast_main_module(program);
    FormattedText text = format_source(module->source, module->length);
    bool is_same = text.length == module->length &&
                   memcmp(text.bytes, module->source, text.length) == 0;
    bool success = true;
    if (!is_same) {
        // Le vrai fichier, si l'auteur a donné un lien.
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
    bool needs_check; // --tree s'en passe : il sert à comprendre une erreur.
    // arguments : le chemin du source, puis la suite de la ligne de commande et NULL.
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
    if (command->execute == format) { // Un import introuvable ne doit pas l'arrêter.
        return modules_load_alone(diagnostics, program, path);
    }
    char *prelude = path_beside_compiler("prelude.azr");
    bool success = modules_load(diagnostics, program, prelude, path);
    free(prelude);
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
    // En dernier : --json avec check, --release avec build.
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
    // Un disque plein, par exemple, n'apparaît qu'ici : printf garde le texte.
    if (fflush(stdout) != 0 || ferror(stdout)) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, "sortie standard");
        success = false;
    }
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
