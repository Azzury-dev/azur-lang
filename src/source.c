// Role: the places where packages come from: a git repository or a local folder.
// Receives: an address and a version.
// Produces: the files of the package, in a folder.
//
// An address can come from the azur.toml of an unknown package. So it is checked, git is
// started without a shell, and nothing of what is downloaded is ever run.

// Makes strdup and strtok_r visible.
#define _POSIX_C_SOURCE 200809L

#include "source.h"

#include "diagnostic.h"
#include "files.h"
#include "memory.h"
#include "system.h"
#include "version.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- Addresses ---

static bool starts_with(const char *text, const char *start) {
    return strncmp(text, start, strlen(start)) == 0;
}

// Only characters without a special meaning for git, TOML or a terminal.
static bool has_safe_characters(const char *text) {
    for (const char *c = text; *c != '\0'; c++) {
        if (!isalnum((unsigned char)*c) && strchr("-._/:@~+%", *c) == NULL) {
            return false;
        }
    }
    return text[0] != '\0' && text[0] != '-';
}

// A version becomes the name of a git reference.
static bool is_safe_version(const char *version) {
    return has_safe_characters(version) && strpbrk(version, ":@~%") == NULL &&
           strstr(version, "..") == NULL && version[0] != '/';
}

// The @ before a version, or NULL. That of git@github.com:user/repo is not one: a / or a :
// follows it.
static const char *find_version(const char *text) {
    const char *at = strrchr(text, '@');
    return at != NULL && at > text && strpbrk(at, ":/") == NULL ? at + 1 : NULL;
}

static bool is_local(const char *address) {
    return system_is_absolute(address) || starts_with(address, "./") || starts_with(address, "../") ||
           strcmp(address, ".") == 0 || strcmp(address, "..") == 0;
}

// user/repo: a single /, and no point at the start.
static bool is_github(const char *address) {
    const char *slash = strchr(address, '/');
    return slash != NULL && slash > address && slash[1] != '\0' &&
           strpbrk(slash + 1, "/:@") == NULL && strpbrk(address, ":@~%") == NULL &&
           address[0] != '.' && slash[1] != '.';
}

// No @ in https://: a password would end up in azur.toml.
static bool is_remote(const char *address) {
    return (starts_with(address, "https://") && strchr(address, '@') == NULL) || starts_with(address, "ssh://") ||
           starts_with(address, "git@");
}

// Removes the last folder of path, which has no / at the start, for "..". Returns false if there
// is none to remove.
static bool go_back(char *path) {
    char *slash = strrchr(path, '/');
    char *last = slash != NULL ? slash + 1 : path;
    if (last[0] == '\0' || strcmp(last, "..") == 0) {
        return false;
    }
    *(slash != NULL ? slash : path) = '\0';
    return true;
}

// base/address without its ./ and with "a/.." removed, so that a folder has a single
// address.
static char *local_address(const char *base, const char *address) {
    char *path = system_is_absolute(address) || strcmp(base, ".") == 0
                     ? strdup(address)
                     : format_text("%s/%s", base, address);
    char *result = allocate(strlen(path) + 3); // Filled with zeros.
    size_t root = system_root_length(path);
    memcpy(result, path, root);
    char *folders = result + root;
    char *rest = NULL;
    for (char *part = strtok_r(path + root, "/", &rest); part != NULL;
         part = strtok_r(NULL, "/", &rest)) {
        bool is_done = strcmp(part, ".") == 0 || (strcmp(part, "..") == 0 && go_back(folders));
        if (!is_done) {
            strcat(strcat(folders, folders[0] != '\0' ? "/" : ""), part);
        }
    }
    free(path);
    // Always recognizable as a folder: never a bare name.
    char *complete = is_local(result) ? strdup(result) : format_text("./%s", result);
    free(result);
    return complete;
}

// The same repository can be written with or without .git, or a final /.
static void remove_ending(char *address) {
    size_t length = strlen(address);
    while (length > 1 && address[length - 1] == '/') {
        address[--length] = '\0';
    }
    if (length > 4 && strcmp(address + length - 4, ".git") == 0) {
        address[length - 4] = '\0';
    }
}

static bool complete_source(const char *base, Source *source) {
    char *written = source->address;
    if (is_local(written)) {
        source->address = local_address(base, written);
        source->is_folder = source->version[0] == '\0';
    } else if (is_github(written)) {
        source->address = format_text("https://github.com/%s", written);
    } else {
        source->address = strdup(written);
        if (!is_remote(written)) {
            free(written);
            return false;
        }
    }
    free(written);
    if (!is_local(source->address)) {
        remove_ending(source->address);
    }
    return true;
}

// The author can write the version as the tag: v1.2.0.
static const char *without_v(const char *version) {
    int numbers[3];
    return version[0] == 'v' && version_parse(version + 1, numbers) ? version + 1 : version;
}

bool source_parse(const char *text, const char *base, Source *source) {
    memset(source, 0, sizeof(*source));
    const char *version = find_version(text);
    size_t length = version != NULL ? (size_t)(version - text) - 1 : strlen(text);
    source->address = copy_start(text, length);
    source->version = strdup(version != NULL ? without_v(version) : "");
    bool success = has_safe_characters(source->address) &&
                   (version == NULL || is_safe_version(version)) &&
                   complete_source(base, source);
    if (!success) {
        diagnostic_report_tool(DIAG_WRONG_ADDRESS, text);
    }
    return success;
}

void source_free(Source *source) {
    free(source->address);
    free(source->version);
}

// --- git ---

#define MAX_ARGUMENTS 32

// Runs git with these arguments, NULL at the end. See run_command for output.
static bool run_git(const char *const *arguments, char **output) {
    // Neither hook, nor link, nor unusual protocol such as ext::, which runs a command.
    const char *safe[] = {"git", "-c", "core.hooksPath=/dev/null", "-c", "core.symlinks=false",
                          "-c", "core.fsmonitor=false", "-c",
                          "core.attributesFile=/dev/null", "-c", "protocol.allow=never",
                          "-c", "protocol.https.allow=always",
                          "-c", "protocol.ssh.allow=always",
                          "-c", "protocol.file.allow=always"};
    size_t count = sizeof(safe) / sizeof(safe[0]);
    char *all[MAX_ARGUMENTS] = {NULL};
    memcpy(all, safe, sizeof(safe));
    for (size_t i = 0; arguments[i] != NULL; i++) {
        all[count++] = (char *)arguments[i];
    }
    return system_run_command(all, output);
}

// The address to give to git. If the current folder is itself in a repository, git would start a
// relative path from the top of this repository. The caller must free the result.
static char *git_address(const Source *source) {
    char *real = is_local(source->address) ? system_real_path(source->address) : NULL;
    return real != NULL ? real : strdup(source->address);
}

// If azur is started by a git hook, these variables would designate another repository.
static void prepare_environment(void) {
    const char *names[] = {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_COMMON_DIR",
                           "GIT_OBJECT_DIRECTORY", "GIT_ALTERNATE_OBJECT_DIRECTORIES",
                           "GIT_NAMESPACE"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        system_unset_variable(names[i]);
    }
    system_set_variable("GIT_ATTR_NOSYSTEM", "1"); // The files must be the same for everybody.
    system_set_variable("GIT_TERMINAL_PROMPT", "0"); // An error rather than a question.
}

static bool is_commit(const char *version) {
    return strlen(version) == 40 && strspn(version, "0123456789abcdef") == 40;
}

static bool fetch_reference(const char *git_option, const char *address,
                            const char *reference) {
    const char *arguments[] = {git_option, "fetch", "--quiet", "--depth=1", "--no-tags", "--",
                               address, reference, NULL};
    return run_git(arguments, NULL);
}

// A version is a commit, a tag with or without v, or a branch. After a failure, reason can
// receive an explanation.
static bool fetch_version(const char *git_option, const char *address, const char *version,
                          const char **reason) {
    if (is_commit(version)) {
        return fetch_reference(git_option, address, version);
    }
    char *references[] = {format_text("refs/tags/v%s", version),
                          format_text("refs/tags/%s", version),
                          format_text("refs/heads/%s", version)};
    const char *arguments[] = {"ls-remote", "--", address, references[0],
                               references[1], references[2], NULL};
    char *found = NULL;
    bool is_reachable = run_git(arguments, &found);
    bool success = false;
    if (is_reachable && found[0] == '\0') {
        *reason = "no tag and no branch has this name";
    }
    for (size_t i = 0; i < sizeof(references) / sizeof(references[0]); i++) {
        if (is_reachable && !success && strstr(found, references[i]) != NULL) {
            success = fetch_reference(git_option, address, references[i]);
        }
        free(references[i]);
    }
    free(found);
    return success;
}

// Writes the files of the commit that was just downloaded.
static bool check_out(const char *git_option, const char *folder, char **found) {
    const char *parse[] = {git_option, "rev-parse", "--verify", "FETCH_HEAD^{commit}", NULL};
    if (!run_git(parse, found)) {
        return false;
    }
    (*found)[strcspn(*found, "\n")] = '\0';

    // The configuration of the user could ask to transform files with a program.
    system_set_variable("GIT_CONFIG_GLOBAL", "/dev/null");
    system_set_variable("GIT_CONFIG_NOSYSTEM", "1");
    char *folder_option = format_text("--work-tree=%s", folder);
    const char *arguments[] = {git_option, folder_option, "checkout", "--quiet", "--force",
                               *found, "--", ".", NULL};
    bool success = run_git(arguments, NULL);
    system_unset_variable("GIT_CONFIG_GLOBAL");
    system_unset_variable("GIT_CONFIG_NOSYSTEM");
    free(folder_option);
    return success;
}

static bool fetch_from_git(const Source *source, const char *commit, const char *folder,
                           char **found, const char **reason) {
    char *repository = format_text("%s.git", folder);
    char *git_option = format_text("--git-dir=%s", repository);
    char *address = git_address(source);
    const char *create[] = {"init", "--quiet", "--bare", "--object-format=sha1", "--",
                            repository, NULL};
    prepare_environment();
    bool success = run_git(create, NULL) &&
                   (commit[0] != '\0' ? fetch_reference(git_option, address, commit)
                                      : fetch_version(git_option, address, source->version,
                                                      reason)) &&
                   system_make_folder(folder) && check_out(git_option, folder, found);
    system_remove_tree(repository);
    free(address);
    free(git_option);
    free(repository);
    return success;
}

static bool fetch_from_folder(const Source *source, const char *folder, char **found,
                              const char **reason) {
    *found = strdup("");
    *reason = system_is_folder(source->address) ? "links and special files are refused"
                                         : "not a folder, or a link";
    return system_is_folder(source->address) && copy_tree(source->address, folder);
}

bool source_fetch(const Source *source, const char *commit, const char *folder, char **found) {
    *found = NULL;
    const char *reason = "see the message of git above";
    bool success = source->is_folder
                       ? fetch_from_folder(source, folder, found, &reason)
                       : fetch_from_git(source, commit, folder, found, &reason);
    if (!success) {
        char *detail = format_text("%s %s (%s)", source->address, source->version, reason);
        diagnostic_report_tool(DIAG_CANNOT_FETCH, detail);
        free(detail);
        free(*found);
        *found = NULL;
    }
    return success;
}

// lines comes from git ls-remote: a commit, a tab and refs/tags/v1.2.0 on each line.
static char *find_latest(char *lines, const char *wanted) {
    int wanted_numbers[3];
    bool must_be_compatible = version_parse(wanted, wanted_numbers);
    int best[3] = {-1, -1, -1};
    char *rest = NULL;
    for (char *line = strtok_r(lines, "\n", &rest); line != NULL;
         line = strtok_r(NULL, "\n", &rest)) {
        const char *prefix = "refs/tags/";
        const char *name = strstr(line, prefix);
        int numbers[3];
        if (name == NULL) {
            continue;
        }
        name += strlen(prefix);
        name += name[0] == 'v' ? 1 : 0;
        if (version_parse(name, numbers) && version_compare(numbers, best) > 0 &&
            (!must_be_compatible || version_is_compatible(numbers, wanted_numbers))) {
            memcpy(best, numbers, sizeof(best));
        }
    }
    return best[0] >= 0 ? format_text("%d.%d.%d", best[0], best[1], best[2]) : NULL;
}

char *source_latest(const Source *source) {
    char *address = git_address(source);
    const char *arguments[] = {"ls-remote", "--tags", "--refs", "--", address, NULL};
    char *lines = NULL;
    char *latest = NULL;
    prepare_environment();
    if (!run_git(arguments, &lines)) {
        diagnostic_report_tool(DIAG_CANNOT_FETCH, source->address);
    } else {
        latest = find_latest(lines, source->version);
        if (latest == NULL) {
            diagnostic_report_tool(DIAG_NO_VERSION, source->address);
        }
    }
    free(address);
    free(lines);
    return latest;
}
