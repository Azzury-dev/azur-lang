// Rôle : le code C présent dans chaque programme Azur compilé.
// Reçoit : les appels produits par codegen.c.
// Produit : l'affichage de print et l'arrêt sur erreur, avec le code de
//           sortie 1.
//
// codegen.c déclare ces fonctions à la main (declare_runtime) : leurs
// paramètres doivent rester identiques des deux côtés.

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

void azur_rt_print(int64_t value);
_Noreturn void azur_rt_overflow(const char *file, int64_t line, int64_t column);
_Noreturn void azur_rt_division_by_zero(const char *file, int64_t line, int64_t column);
_Noreturn void azur_rt_zero_step(const char *file, int64_t line, int64_t column);

// La fonction main du programme Azur.
void azur_fn_main(void);

// --- Messages ---
// Tous les messages affichés par un programme compilé sont ici. Même format que
// ceux du compilateur, avec les codes E02xx.

#define OVERFLOW_MESSAGE "E0201 : dépassement, le résultat ne tient pas dans un int"
#define DIVISION_MESSAGE "E0202 : division par zéro"
#define STEP_MESSAGE "E0204 : le pas d'un for ne peut pas être 0"
#define OUTPUT_MESSAGE "azur: erreur E0203 : écriture de la sortie impossible\n"

// --- Erreurs ---

_Noreturn static void stop_with_error(const char *file, int64_t line, int64_t column,
                                      const char *message) {
    // Ce que print a déjà affiché doit apparaître avant l'erreur.
    fflush(stdout);
    fprintf(stderr, "%s:%" PRId64 ":%" PRId64 ": erreur %s\n",
            file, line, column, message);
    exit(EXIT_FAILURE);
}

_Noreturn void azur_rt_overflow(const char *file, int64_t line, int64_t column) {
    stop_with_error(file, line, column, OVERFLOW_MESSAGE);
}

_Noreturn void azur_rt_division_by_zero(const char *file, int64_t line, int64_t column) {
    stop_with_error(file, line, column, DIVISION_MESSAGE);
}

_Noreturn void azur_rt_zero_step(const char *file, int64_t line, int64_t column) {
    stop_with_error(file, line, column, STEP_MESSAGE);
}

// --- Fonctions fournies ---

void azur_rt_print(int64_t value) {
    printf("%" PRId64 "\n", value);
}

// --- Démarrage ---

int main(void) {
    azur_fn_main();

    // printf garde le texte en attente : un disque plein ne se voit qu'ici.
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fputs(OUTPUT_MESSAGE, stderr);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
