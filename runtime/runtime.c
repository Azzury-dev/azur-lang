// Rôle : le code C présent dans chaque programme Azur compilé.
// Reçoit : les appels produits par codegen.c.
// Produit : l'affichage de print, les objets en mémoire et l'arrêt sur erreur,
//           avec le code de sortie 1.
//
// codegen.c déclare ces fonctions à la main (declare_runtime) : leurs
// paramètres doivent rester identiques des deux côtés.

#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Un objet compté. references est le nombre d'endroits qui le possèdent. Une
// valeur négative désigne une constante du programme, jamais comptée ni libérée.
// destroy rend les objets que celui-ci possède avec azur_rt_drop, ou vaut NULL s'il
// n'en contient pas. Celles des structs sont créées par codegen.c.
typedef struct Object Object;
typedef void Destroy(Object *object, Object **dead);
struct Object {
    union {
        int64_t references;
        Object *next_dead; // Une fois mort : voir azur_rt_drop.
    };
    Destroy *destroy;
};

// codegen.c crée des constantes de cette forme (generate_string). bytes finit par
// un '\0', non compté dans length, pour servir aussi de texte en C.
typedef struct {
    Object object;
    int64_t length;
    char bytes[];
} String;

void azur_rt_retain(Object *object);
void azur_rt_release(Object *object);
void azur_rt_drop(Object *object, Object **dead);
Object *azur_rt_new_object(int64_t size, Destroy *destroy);
String *azur_rt_string_from_int(int64_t value);
String *azur_rt_string_from_float(double value);
String *azur_rt_string_from_bool(bool value);
int64_t azur_rt_string_length(const String *string);
bool azur_rt_string_equal(const String *left, const String *right);
String *azur_rt_concatenate(const String *left, const String *right);

void azur_rt_print_string(const String *string);
void azur_rt_print_int(int64_t value);
void azur_rt_print_float(double value);
void azur_rt_print_bool(bool value);
_Noreturn void azur_rt_overflow(const char *file, int64_t line, int64_t column);
_Noreturn void azur_rt_division_by_zero(const char *file, int64_t line, int64_t column);
_Noreturn void azur_rt_zero_step(const char *file, int64_t line, int64_t column);
_Noreturn void azur_rt_conversion(const char *file, int64_t line, int64_t column);

// La fonction main du programme Azur.
void azur_fn_main(void);

// --- Messages ---
// Tous les messages affichés par un programme compilé sont ici. Même format que
// ceux du compilateur, avec les codes E02xx.

#define OVERFLOW_MESSAGE "E0201 : dépassement, le résultat ne tient pas dans un int"
#define DIVISION_MESSAGE "E0202 : division par zéro"
#define STEP_MESSAGE "E0204 : le pas d'un for ne peut pas être 0"
#define CONVERSION_MESSAGE "E0205 : ce float ne tient pas dans un int"
#define OUTPUT_MESSAGE "azur: erreur E0203 : écriture de la sortie impossible\n"
#define MEMORY_MESSAGE "azur: erreur E0206 : mémoire insuffisante\n"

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

_Noreturn void azur_rt_conversion(const char *file, int64_t line, int64_t column) {
    stop_with_error(file, line, column, CONVERSION_MESSAGE);
}

// --- Objets ---
// NULL représente nil : le compter ou le rendre est permis et ne fait rien.

// Mémoire non initialisée après l'en-tête. L'objet appartient à l'appelant.
Object *azur_rt_new_object(int64_t size, Destroy *destroy) {
    Object *object = malloc((size_t)size);
    if (object == NULL) {
        fflush(stdout);
        fputs(MEMORY_MESSAGE, stderr);
        exit(EXIT_FAILURE);
    }
    object->references = 1;
    object->destroy = destroy;
    return object;
}

void azur_rt_retain(Object *object) {
    if (object != NULL && object->references >= 0) {
        object->references++;
    }
}

// Rend une référence. Si c'était la dernière, l'objet rejoint la liste dead au lieu
// d'être libéré tout de suite. Sinon, libérer une liste chaînée d'un million
// d'éléments ferait un million d'appels imbriqués, et la pile n'y suffirait pas.
void azur_rt_drop(Object *object, Object **dead) {
    if (object == NULL || object->references < 0) {
        return;
    }
    object->references--;
    if (object->references == 0) {
        object->next_dead = *dead;
        *dead = object;
    }
}

void azur_rt_release(Object *object) {
    Object *dead = NULL;
    azur_rt_drop(object, &dead);
    while (dead != NULL) {
        Object *current = dead;
        dead = current->next_dead;
        if (current->destroy != NULL) {
            current->destroy(current, &dead);
        }
        free(current);
    }
}

// --- Texte d'un float ---

#define FLOAT_TEXT_SIZE 32

// Écrit value avec 15 à 17 chiffres, sans perdre d'information : le texte relu
// redonne exactement la même valeur.
static void format_float(double value, char text[FLOAT_TEXT_SIZE]) {
    if (isnan(value)) {
        // printf écrirait parfois « -nan », un signe qui n'a pas de sens ici.
        strcpy(text, "nan");
        return;
    }

    // 15 chiffres suffisent souvent, 17 suffisent toujours.
    for (int digits = 15; digits <= 17; digits++) {
        snprintf(text, FLOAT_TEXT_SIZE, "%.*g", digits, value);
        if (strtod(text, NULL) == value) {
            break;
        }
    }
    // « 3 » se lirait comme un int. « inf » et « 1e+20 » n'ont pas ce problème.
    if (strspn(text, "-0123456789") == strlen(text)) {
        strcat(text, ".0");
    }
}

// --- Textes ---

// bytes est à remplir par l'appelant, sauf le '\0' final.
static String *new_string(size_t length) {
    String *string = (String *)azur_rt_new_object((int64_t)(sizeof(String) + length + 1), NULL);
    string->length = (int64_t)length;
    string->bytes[length] = '\0';
    return string;
}

static String *copy_text(const char *text) {
    String *string = new_string(strlen(text));
    memcpy(string->bytes, text, strlen(text));
    return string;
}

String *azur_rt_string_from_int(int64_t value) {
    char text[32];
    snprintf(text, sizeof(text), "%" PRId64, value);
    return copy_text(text);
}

String *azur_rt_string_from_float(double value) {
    char text[FLOAT_TEXT_SIZE];
    format_float(value, text);
    return copy_text(text);
}

String *azur_rt_string_from_bool(bool value) {
    return copy_text(value ? "true" : "false");
}

int64_t azur_rt_string_length(const String *string) {
    return string->length;
}

bool azur_rt_string_equal(const String *left, const String *right) {
    return left->length == right->length &&
           memcmp(left->bytes, right->bytes, (size_t)left->length) == 0;
}

String *azur_rt_concatenate(const String *left, const String *right) {
    size_t left_length = (size_t)left->length;
    size_t right_length = (size_t)right->length;
    String *result = new_string(left_length + right_length);
    memcpy(result->bytes, left->bytes, left_length);
    memcpy(result->bytes + left_length, right->bytes, right_length);
    return result;
}

// --- Fonctions fournies ---

void azur_rt_print_string(const String *string) {
    fwrite(string->bytes, 1, (size_t)string->length, stdout);
    putchar('\n');
}

void azur_rt_print_int(int64_t value) {
    printf("%" PRId64 "\n", value);
}

void azur_rt_print_float(double value) {
    char text[FLOAT_TEXT_SIZE];
    format_float(value, text);
    puts(text);
}

void azur_rt_print_bool(bool value) {
    puts(value ? "true" : "false");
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
