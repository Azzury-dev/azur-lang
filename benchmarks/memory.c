// Role: measure the maximum memory of a program.
// Receives: a file where to write the result, then the command to run.
// Produces: the memory in KB in this file, and the exit code of the command.
//
// This launcher must stay tiny: Linux counts in the measure the memory of the one
// that starts the program. With Python, everything seemed to use at least 16 MB.

#define _DEFAULT_SOURCE

#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 3) {
        return 1;
    }
    pid_t child = fork();
    if (child == 0) {
        execvp(argv[2], argv + 2);
        _exit(127);
    }
    int status = 0;
    struct rusage usage;
    if (child < 0 || wait4(child, &status, 0, &usage) < 0) {
        return 1;
    }
    FILE *result = fopen(argv[1], "w");
    if (result == NULL) {
        return 1;
    }
    fprintf(result, "%ld\n", usage.ru_maxrss);
    fclose(result);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
