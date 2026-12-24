// Rôle : mesurer la mémoire maximale d'un programme.
// Reçoit : un fichier où écrire le résultat, puis la commande à lancer.
// Produit : la mémoire en Ko dans ce fichier, et le code de sortie de la commande.
//
// Ce lanceur doit rester minuscule : Linux compte dans la mesure la mémoire de celui
// qui lance le programme. Avec Python, tout semblait donc utiliser au moins 16 Mo.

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
