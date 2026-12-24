// Rôle : le code C présent dans chaque programme Azur compilé.
// Reçoit : les appels produits par codegen.c.
// Produit : l'affichage de print, les objets en mémoire, les textes et l'arrêt sur
//           erreur, avec le code de sortie 1.
//
// codegen.c déclare une partie de ces fonctions (declare_runtime), et prelude.azr
// l'autre : leurs paramètres doivent rester identiques des deux côtés.

// Rend visibles les fonctions de Linux : memmem, getline, sigaltstack...
#define _GNU_SOURCE

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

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

// Une struct que des champs weak peuvent désigner a un troisième champ caché. Ces champs ne
// contiennent pas son adresse mais celle de weak, un objet compté comme les autres, qui
// oublie la struct quand elle est libérée.
typedef struct Weak Weak;
typedef struct {
    Object object;
    Weak *weak; // NULL tant qu'aucun champ weak ne l'a désignée.
} WeakTarget;

struct Weak {
    Object object;
    WeakTarget *target; // NULL une fois la struct libérée.
};

// Tableau. codegen.c lit ces champs directement (array_layout).
typedef struct {
    Object object;
    int64_t length;
    int64_t capacity; // Nombre de cases réservées dans data.
    char *data;       // Les valeurs, l'une après l'autre.
} Array;

// Une clé de dictionnaire et sa valeur.
typedef struct {
    int64_t key;   // L'int, ou l'adresse du String.
    int64_t value; // Assez grand pour tous les types d'Azur. Écrit par codegen.c.
    uint64_t hash;
    bool has_string_key;
    bool is_removed;
} Entry;

// Dictionnaire. entries garde l'ordre d'ajout. slots sert à trouver une clé : on commence à
// la place que donne son hash, et on avance jusqu'à la trouver ou jusqu'à une place vide.
// codegen.c lit directement length et additions (dictionary_layout).
typedef struct {
    Object object;
    int64_t length;      // Nombre de clés présentes.
    int64_t additions;   // Nombre de clés ajoutées depuis sa création.
    int64_t entry_count; // Cases utilisées dans entries, clés retirées comprises.
    int64_t capacity;    // Cases réservées : 0 ou une puissance de 2.
    Entry *entries;
    int64_t *slots; // 2 * capacity places : 0 si vide, sinon le rang dans entries plus 1.
    bool has_objects; // Les valeurs sont des objets.
} Dictionary;

// Ce que contient un any. codegen.c ne lit pas ces champs lui-même. nil est l'adresse nulle.
typedef enum { ANY_NIL, ANY_INT, ANY_FLOAT, ANY_BOOL, ANY_STRING, ANY_TABLE } AnyKind;

typedef struct {
    Object object;
    AnyKind kind;
    union {
        int64_t int_value;
        double float_value;
        bool bool_value;
        String *string;
        Dictionary *table; // Ses valeurs sont des Any.
        Object *content;   // string ou table, au choix.
    };
} Any;

void azur_rt_destroy(Object *object);
void azur_rt_release(Object *object);
void azur_rt_drop(Object *object, Object **dead);
Object *azur_rt_new_object(int64_t size, Destroy *destroy);
Weak *azur_rt_weak_from(WeakTarget *target);
WeakTarget *azur_rt_weak_target(const Weak *weak);
void azur_rt_forget_target(WeakTarget *target, Object **dead);
String *azur_rt_string_from_int(int64_t value);
String *azur_rt_string_from_c(const char *text);
String *azur_rt_string_from_float(double value);
String *azur_rt_string_from_bool(bool value);
int64_t azur_rt_string_length(const String *string);
bool azur_rt_string_equal(const String *left, const String *right);
String *azur_rt_concatenate(const String **parts, int64_t count);

void azur_rt_print_string(const String *string);
void azur_rt_print_int(int64_t value);
void azur_rt_print_float(double value);
void azur_rt_print_bool(bool value);
void azur_rt_overflow(const char *file, int64_t line, int64_t column);
void azur_rt_division_by_zero(const char *file, int64_t line, int64_t column);
void azur_rt_zero_step(const char *file, int64_t line, int64_t column);
void azur_rt_conversion(const char *file, int64_t line, int64_t column);
void azur_rt_outside(const char *file, int64_t line, int64_t column, int64_t index,
                     int64_t length);
void azur_rt_error(const char *file, int64_t line, int64_t column, const String *message);
void azur_rt_contract(const char *file, int64_t line, int64_t column, const char *contract);
void azur_rt_begin_pcall(void);
String *azur_rt_end_pcall(void);
void azur_rt_c_int(const char *file, int64_t line, int64_t column);
Array *azur_rt_new_array(int64_t length, int64_t element_size, bool has_objects);
void azur_rt_array_append(const char *file, int64_t line, int64_t column, Array *array,
                          int64_t index, int64_t element_size);
void azur_rt_array_remove(const char *file, int64_t line, int64_t column, Array *array,
                          int64_t index);
Dictionary *azur_rt_new_dictionary(bool has_objects);
int64_t *azur_rt_dictionary_find(const Dictionary *dictionary, int64_t key, bool is_string);
int64_t *azur_rt_dictionary_add(Dictionary *dictionary, int64_t key, bool is_string);
void azur_rt_dictionary_remove(Dictionary *dictionary, int64_t key, bool is_string);
void azur_rt_dictionary_set_any(Dictionary *dictionary, int64_t key, bool is_string, Any *value);
Entry *azur_rt_dictionary_next(const Dictionary *dictionary, int64_t *position);
void azur_rt_added_key(const char *file, int64_t line, int64_t column);

Any *azur_rt_any_from_int(int64_t value);
Any *azur_rt_any_from_float(double value);
Any *azur_rt_any_from_bool(bool value);
Any *azur_rt_any_from_string(String *value);
Any *azur_rt_any_from_table(Dictionary *value);
Any *azur_rt_any_from_key(const Entry *entry);
int64_t azur_rt_any_to_int(const char *file, int64_t line, int64_t column, const Any *any);
double azur_rt_any_to_float(const char *file, int64_t line, int64_t column, const Any *any);
bool azur_rt_any_to_bool(const char *file, int64_t line, int64_t column, const Any *any);
String *azur_rt_any_to_string(const char *file, int64_t line, int64_t column, const Any *any);
Dictionary *azur_rt_any_to_table(const char *file, int64_t line, int64_t column,
                                 const Any *any);
int64_t azur_rt_any_length(const char *file, int64_t line, int64_t column, const Any *any);
void azur_rt_any_check_key(const char *file, int64_t line, int64_t column, const Any *key);
bool azur_rt_any_is_string(const Any *any);
int64_t azur_rt_any_key(const Any *key);
bool azur_rt_any_equal(const Any *left, const Any *right);
String *azur_rt_any_type(const Any *any);
String *azur_rt_string_from_any(const Any *any);
void azur_rt_print_any(const Any *any);

// Appelées par prelude.azr.
String *azur_rt_sub(const String *text, int64_t first, int64_t last);
int64_t azur_rt_find(const String *text, const String *searched, int64_t start);
Array *azur_rt_split(const String *text, const String *separator);
String *azur_rt_join(const Array *texts, const String *separator);
int64_t azur_rt_byte(const String *text, int64_t index);
bool azur_rt_is_int(const String *text);
int64_t azur_rt_to_int(const String *text);
bool azur_rt_is_float(const String *text);
double azur_rt_to_float(const String *text);
String *azur_rt_read_line(void);
Array *azur_rt_program_args(void);

// Produite par codegen.c : lance le programme Azur.
void azur_start(void);

// --- Messages ---
// Tous les messages affichés par un programme compilé sont ici. Même format que
// ceux du compilateur, avec les codes E02xx.

#define OVERFLOW_MESSAGE "dépassement, le résultat ne tient pas dans un int"
#define DIVISION_MESSAGE "division par zéro"
#define STEP_MESSAGE "le pas d'un for ne peut pas être 0"
#define CONVERSION_MESSAGE "ce float ne tient pas dans un int"
#define OUTSIDE_MESSAGE "indice %" PRId64 " hors limites (longueur %" PRId64 ")"
#define REMOVE_MESSAGE                                                              \
    "seule la dernière case peut recevoir nil (indice %" PRId64 ", longueur %" PRId64 ")"
#define C_INT_MESSAGE "cet int ne tient pas dans un c_int (32 bits)"
#define CONTRACT_MESSAGE "contrat non respecté : "
#define ADDED_KEY_MESSAGE "clé ajoutée au dictionnaire pendant son parcours par pairs"
#define ANY_MESSAGE "mauvais type dans un any : %s attendu, %s reçu"
#define STACK_MESSAGE                                                               \
    "azur: erreur E0210 : trop d'appels imbriqués, sans doute une récursion infinie\n"
#define OUTPUT_MESSAGE "azur: erreur E0203 : écriture de la sortie impossible\n"
#define MEMORY_MESSAGE "azur: erreur E0206 : mémoire insuffisante\n"

// --- Erreurs ---

static String *copy_bytes(const char *bytes, size_t length);
static void *check_memory(void *memory);

// Vrai entre une erreur rattrapable et la fin du pcall qui la rattrape. Le code produit
// lit cette variable après chaque appel : si elle est vraie, la fonction en cours rend ses
// objets et revient aussitôt à son appelante.
bool azur_rt_has_failed;
static int64_t pcall_depth;   // Nombre de pcall en cours.
static String *error_message; // Seulement quand azur_rt_has_failed est vrai.

// Revient à l'appelant si un pcall est en cours, sinon arrête le programme.
static void raise_error(const char *file, int64_t line, int64_t column, const char *code,
                        const char *message, size_t length) {
    if (pcall_depth > 0) {
        error_message = copy_bytes(message, length);
        azur_rt_has_failed = true;
        return;
    }
    // Ce que print a déjà affiché doit apparaître avant l'erreur.
    fflush(stdout);
    fprintf(stderr, "%s:%" PRId64 ":%" PRId64 ": erreur %s : ", file, line, column, code);
    fwrite(message, 1, length, stderr);
    fputc('\n', stderr);
    exit(EXIT_FAILURE);
}

static void raise_text(const char *file, int64_t line, int64_t column, const char *code,
                       const char *message) {
    raise_error(file, line, column, code, message, strlen(message));
}

void azur_rt_overflow(const char *file, int64_t line, int64_t column) {
    raise_text(file, line, column, "E0201", OVERFLOW_MESSAGE);
}

void azur_rt_division_by_zero(const char *file, int64_t line, int64_t column) {
    raise_text(file, line, column, "E0202", DIVISION_MESSAGE);
}

void azur_rt_zero_step(const char *file, int64_t line, int64_t column) {
    raise_text(file, line, column, "E0204", STEP_MESSAGE);
}

void azur_rt_conversion(const char *file, int64_t line, int64_t column) {
    raise_text(file, line, column, "E0205", CONVERSION_MESSAGE);
}

void azur_rt_c_int(const char *file, int64_t line, int64_t column) {
    raise_text(file, line, column, "E0209", C_INT_MESSAGE);
}

void azur_rt_added_key(const char *file, int64_t line, int64_t column) {
    raise_text(file, line, column, "E0213", ADDED_KEY_MESSAGE);
}

// error("...") dans le programme.
void azur_rt_error(const char *file, int64_t line, int64_t column, const String *message) {
    raise_error(file, line, column, "E0211", message->bytes, (size_t)message->length);
}

// contract cite la condition, par exemple « requires n > 0 ».
void azur_rt_contract(const char *file, int64_t line, int64_t column, const char *contract) {
    size_t length = strlen(CONTRACT_MESSAGE) + strlen(contract);
    char *message = check_memory(malloc(length + 1));
    strcpy(stpcpy(message, CONTRACT_MESSAGE), contract);
    raise_error(file, line, column, "E0212", message, length);
    free(message);
}

// format contient deux %d : l'indice, puis la longueur.
static void raise_index_error(const char *file, int64_t line, int64_t column,
                              const char *code, const char *format, int64_t index,
                              int64_t length) {
    char message[128];
    snprintf(message, sizeof(message), format, index, length);
    raise_text(file, line, column, code, message);
}

void azur_rt_outside(const char *file, int64_t line, int64_t column, int64_t index,
                     int64_t length) {
    raise_index_error(file, line, column, "E0207", OUTSIDE_MESSAGE, index, length);
}

// Le code produit appelle la fonction entre begin_pcall et end_pcall.
void azur_rt_begin_pcall(void) {
    pcall_depth++;
}

// Renvoie le message de l'erreur, ou NULL si tout s'est bien passé.
String *azur_rt_end_pcall(void) {
    pcall_depth--;
    if (!azur_rt_has_failed) {
        return NULL;
    }
    azur_rt_has_failed = false;
    return error_message;
}

// --- Objets ---
// NULL représente nil : le compter ou le rendre est permis et ne fait rien. codegen.c écrit
// lui-même les fonctions qui augmentent et diminuent le compteur : ce sont les plus
// appelées de toutes, et LLVM peut alors les recopier là où elles servent.

// Renvoie memory, ou arrête le programme si la réservation a échoué.
static void *check_memory(void *memory) {
    if (memory == NULL) {
        fflush(stdout);
        fputs(MEMORY_MESSAGE, stderr);
        exit(EXIT_FAILURE);
    }
    return memory;
}

// Mémoire non initialisée après l'en-tête. L'objet appartient à l'appelant.
Object *azur_rt_new_object(int64_t size, Destroy *destroy) {
    Object *object = check_memory(malloc((size_t)size));
    object->references = 1;
    object->destroy = destroy;
    return object;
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

// Libère un objet dont le compteur vient d'arriver à zéro, et ceux qu'il était seul à
// posséder.
void azur_rt_destroy(Object *object) {
    if (object->destroy == NULL) {
        free(object); // Le cas le plus courant : un texte, ou une struct sans objet.
        return;
    }
    Object *dead = object;
    dead->next_dead = NULL;
    while (dead != NULL) {
        Object *current = dead;
        dead = current->next_dead;
        if (current->destroy != NULL) {
            current->destroy(current, &dead);
        }
        free(current);
    }
}


// Comme .release dans codegen.c, pour les endroits où la vitesse ne compte pas.
void azur_rt_release(Object *object) {
    Object *dead = NULL;
    azur_rt_drop(object, &dead);
    if (dead != NULL) {
        azur_rt_destroy(dead);
    }
}

// Comme .retain dans codegen.c.
static void retain(Object *object) {
    if (object != NULL && object->references >= 0) {
        object->references++;
    }
}

// --- Références weak ---

// Ce qu'il faut ranger dans un champ weak pour désigner target. L'appelant le possède.
Weak *azur_rt_weak_from(WeakTarget *target) {
    if (target == NULL) {
        return NULL;
    }
    if (target->weak == NULL) {
        target->weak = (Weak *)azur_rt_new_object(sizeof(Weak), NULL);
        target->weak->target = target;
    }
    target->weak->object.references++;
    return target->weak;
}

// Ce que désigne un champ weak, ou NULL. La struct n'est que prêtée.
WeakTarget *azur_rt_weak_target(const Weak *weak) {
    return weak != NULL ? weak->target : NULL;
}

// target va être libérée : ses champs weak vaudront nil. Même usage que azur_rt_drop.
void azur_rt_forget_target(WeakTarget *target, Object **dead) {
    if (target->weak != NULL) {
        target->weak->target = NULL;
        azur_rt_drop(&target->weak->object, dead);
    }
}

// --- Tableaux ---

static void destroy_array(Object *object, Object **dead) {
    (void)dead;
    free(((Array *)object)->data);
}

static void destroy_array_of_objects(Object *object, Object **dead) {
    Array *array = (Array *)object;
    Object **elements = (Object **)array->data;
    for (int64_t i = 0; i < array->length; i++) {
        azur_rt_drop(elements[i], dead);
    }
    free(array->data);
}

// Les length premières cases sont à remplir par l'appelant.
Array *azur_rt_new_array(int64_t length, int64_t element_size, bool has_objects) {
    Destroy *destroy = has_objects ? destroy_array_of_objects : destroy_array;
    Array *array = (Array *)azur_rt_new_object(sizeof(Array), destroy);
    array->length = length;
    array->capacity = length;
    array->data = length > 0 ? check_memory(malloc((size_t)(length * element_size))) : NULL;
    return array;
}

// Garantit la place d'une valeur de plus.
static void grow_array(Array *array, int64_t element_size) {
    if (array->length == array->capacity) {
        // Doubler évite de tout recopier à chaque ajout.
        array->capacity = array->capacity > 0 ? array->capacity * 2 : 4;
        size_t size = (size_t)(array->capacity * element_size);
        array->data = check_memory(realloc(array->data, size));
    }
}

// Ajoute une case remplie de zéros à la fin. index doit être celui de cette case :
// un tableau n'a jamais de trou.
void azur_rt_array_append(const char *file, int64_t line, int64_t column, Array *array,
                          int64_t index, int64_t element_size) {
    if (index != array->length + 1) {
        raise_index_error(file, line, column, "E0207", OUTSIDE_MESSAGE, index,
                          array->length);
        return;
    }
    grow_array(array, element_size);
    memset(array->data + array->length * element_size, 0, (size_t)element_size);
    array->length++;
}

void azur_rt_array_remove(const char *file, int64_t line, int64_t column, Array *array,
                          int64_t index) {
    if (index != array->length || index == 0) {
        raise_index_error(file, line, column, "E0208", REMOVE_MESSAGE, index,
                          array->length);
        return;
    }
    array->length--;
    if (array->object.destroy == destroy_array_of_objects) {
        azur_rt_release(((Object **)array->data)[array->length]);
    }
}

// --- Dictionnaires ---

static void destroy_dictionary(Object *object, Object **dead) {
    Dictionary *dictionary = (Dictionary *)object;
    for (int64_t i = 0; i < dictionary->entry_count; i++) {
        const Entry *entry = &dictionary->entries[i];
        if (entry->is_removed) {
            continue;
        }
        if (entry->has_string_key) {
            azur_rt_drop((Object *)entry->key, dead);
        }
        if (dictionary->has_objects) {
            azur_rt_drop((Object *)entry->value, dead);
        }
    }
    free(dictionary->entries);
    free(dictionary->slots);
}

Dictionary *azur_rt_new_dictionary(bool has_objects) {
    Dictionary *dictionary =
        (Dictionary *)azur_rt_new_object(sizeof(Dictionary), destroy_dictionary);
    // Tout le reste vaut zéro, sauf l'en-tête déjà rempli.
    Object header = dictionary->object;
    *dictionary = (Dictionary){.object = header, .has_objects = has_objects};
    return dictionary;
}

// Nombre qui dépend de toute la clé, pour répartir les clés dans slots.
static uint64_t hash_key(int64_t key, bool is_string) {
    uint64_t hash = 14695981039346656037u; // Méthode FNV-1a, avec ses deux constantes.
    if (is_string) {
        const String *text = (const String *)key;
        for (int64_t i = 0; i < text->length; i++) {
            hash = (hash ^ (unsigned char)text->bytes[i]) * 1099511628211u;
        }
    } else {
        hash = (hash ^ (uint64_t)key) * 1099511628211u;
    }
    return hash ^ (hash >> 32); // slots n'utilise que les bits du bas.
}

static bool has_key(const Entry *entry, int64_t key, bool is_string) {
    return entry->has_string_key == is_string &&
           (entry->key == key ||
            (is_string && azur_rt_string_equal((const String *)entry->key,
                                               (const String *)key)));
}

// Renvoie NULL si la clé est absente.
static Entry *find_entry(const Dictionary *dictionary, int64_t key, bool is_string,
                         uint64_t hash) {
    if (dictionary->length == 0) {
        return NULL;
    }
    uint64_t mask = (uint64_t)dictionary->capacity * 2 - 1;
    // Il y a toujours une place vide, car slots est deux fois plus grand que entries.
    for (uint64_t slot = hash & mask; dictionary->slots[slot] != 0; slot = (slot + 1) & mask) {
        Entry *entry = &dictionary->entries[dictionary->slots[slot] - 1];
        if (entry->hash == hash && !entry->is_removed && has_key(entry, key, is_string)) {
            return entry;
        }
    }
    return NULL;
}

// Range entry à la fin de entries, où il doit rester une case.
static Entry *append_entry(Dictionary *dictionary, Entry entry) {
    uint64_t mask = (uint64_t)dictionary->capacity * 2 - 1;
    uint64_t slot = entry.hash & mask;
    while (dictionary->slots[slot] != 0) {
        slot = (slot + 1) & mask;
    }
    Entry *place = &dictionary->entries[dictionary->entry_count];
    *place = entry;
    dictionary->entry_count++;
    dictionary->slots[slot] = dictionary->entry_count;
    return place;
}

// Fait de la place : oublie les clés retirées, et réserve deux fois celle qui sert.
static void grow_dictionary(Dictionary *dictionary) {
    Entry *old = dictionary->entries;
    int64_t old_count = dictionary->entry_count;
    int64_t capacity = 8;
    while (capacity < dictionary->length * 2) {
        capacity *= 2;
    }
    free(dictionary->slots);
    dictionary->capacity = capacity;
    dictionary->entry_count = 0;
    dictionary->entries = check_memory(calloc((size_t)capacity, sizeof(Entry)));
    dictionary->slots = check_memory(calloc((size_t)capacity * 2, sizeof(int64_t)));
    for (int64_t i = 0; i < old_count; i++) {
        if (!old[i].is_removed) {
            append_entry(dictionary, old[i]);
        }
    }
    free(old);
}

// Adresse de la valeur, ou NULL si la clé est absente.
int64_t *azur_rt_dictionary_find(const Dictionary *dictionary, int64_t key, bool is_string) {
    Entry *entry = find_entry(dictionary, key, is_string, hash_key(key, is_string));
    return entry != NULL ? &entry->value : NULL;
}

// Adresse de la valeur, après avoir ajouté la clé si elle manque. Une nouvelle valeur
// contient des zéros, donc nil. key reste à l'appelant : le dictionnaire la compte à part.
int64_t *azur_rt_dictionary_add(Dictionary *dictionary, int64_t key, bool is_string) {
    uint64_t hash = hash_key(key, is_string);
    Entry *entry = find_entry(dictionary, key, is_string, hash);
    if (entry != NULL) {
        return &entry->value;
    }
    if (dictionary->entry_count == dictionary->capacity) {
        grow_dictionary(dictionary);
    }
    if (is_string) {
        retain((Object *)key);
    }
    dictionary->length++;
    dictionary->additions++;
    Entry added = {.key = key, .hash = hash, .has_string_key = is_string};
    return &append_entry(dictionary, added)->value;
}

// Ne fait rien si la clé est absente, comme en Lua.
void azur_rt_dictionary_remove(Dictionary *dictionary, int64_t key, bool is_string) {
    Entry *entry = find_entry(dictionary, key, is_string, hash_key(key, is_string));
    if (entry == NULL) {
        return;
    }
    // La case reste utilisée : un parcours en cours garde ainsi sa position.
    entry->is_removed = true;
    dictionary->length--;
    if (entry->has_string_key) {
        azur_rt_release((Object *)entry->key);
    }
    if (dictionary->has_objects) {
        azur_rt_release((Object *)entry->value);
    }
}

// Pour pairs : donne la clé suivante à partir de position, qui avance, ou NULL à la fin.
Entry *azur_rt_dictionary_next(const Dictionary *dictionary, int64_t *position) {
    while (*position < dictionary->entry_count) {
        Entry *entry = &dictionary->entries[*position];
        (*position)++;
        if (!entry->is_removed) {
            return entry;
        }
    }
    return NULL;
}

// Range un any, que l'on possède. nil retire la clé, comme en Lua.
void azur_rt_dictionary_set_any(Dictionary *dictionary, int64_t key, bool is_string,
                                Any *value) {
    if (value == NULL) {
        azur_rt_dictionary_remove(dictionary, key, is_string);
        return;
    }
    int64_t *place = azur_rt_dictionary_add(dictionary, key, is_string);
    Object *old = (Object *)*place;
    *place = (int64_t)value;
    azur_rt_release(old);
}

// --- any ---

static void destroy_any(Object *object, Object **dead) {
    azur_rt_drop(((Any *)object)->content, dead);
}

static Any *new_any(AnyKind kind) {
    bool has_content = kind == ANY_STRING || kind == ANY_TABLE;
    Any *any = (Any *)azur_rt_new_object(sizeof(Any), has_content ? destroy_any : NULL);
    any->kind = kind;
    return any;
}

Any *azur_rt_any_from_int(int64_t value) {
    Any *any = new_any(ANY_INT);
    any->int_value = value;
    return any;
}

Any *azur_rt_any_from_float(double value) {
    Any *any = new_any(ANY_FLOAT);
    any->float_value = value;
    return any;
}

Any *azur_rt_any_from_bool(bool value) {
    Any *any = new_any(ANY_BOOL);
    any->bool_value = value;
    return any;
}

// Prend value à l'appelant. Un string? peut valoir nil.
Any *azur_rt_any_from_string(String *value) {
    if (value == NULL) {
        return NULL;
    }
    Any *any = new_any(ANY_STRING);
    any->string = value;
    return any;
}

Any *azur_rt_any_from_table(Dictionary *value) {
    Any *any = new_any(ANY_TABLE);
    any->table = value;
    return any;
}

Any *azur_rt_any_from_key(const Entry *entry) {
    if (!entry->has_string_key) {
        return azur_rt_any_from_int(entry->key);
    }
    retain((Object *)entry->key);
    return azur_rt_any_from_string((String *)entry->key);
}

static AnyKind any_kind(const Any *any) {
    return any != NULL ? any->kind : ANY_NIL;
}

static const char *any_type_name(const Any *any) {
    static const char *const names[] = {
        [ANY_NIL] = "nil",   [ANY_INT] = "int",       [ANY_FLOAT] = "float",
        [ANY_BOOL] = "bool", [ANY_STRING] = "string", [ANY_TABLE] = "table",
    };
    return names[any_kind(any)];
}

static void raise_wrong_any(const char *file, int64_t line, int64_t column,
                            const char *expected, const Any *any) {
    char message[128];
    snprintf(message, sizeof(message), ANY_MESSAGE, expected, any_type_name(any));
    raise_text(file, line, column, "E0214", message);
}

int64_t azur_rt_any_to_int(const char *file, int64_t line, int64_t column, const Any *any) {
    if (any_kind(any) != ANY_INT) {
        raise_wrong_any(file, line, column, "int", any);
        return 0;
    }
    return any->int_value;
}

double azur_rt_any_to_float(const char *file, int64_t line, int64_t column, const Any *any) {
    if (any_kind(any) != ANY_FLOAT) {
        raise_wrong_any(file, line, column, "float", any);
        return 0;
    }
    return any->float_value;
}

bool azur_rt_any_to_bool(const char *file, int64_t line, int64_t column, const Any *any) {
    if (any_kind(any) != ANY_BOOL) {
        raise_wrong_any(file, line, column, "bool", any);
        return false;
    }
    return any->bool_value;
}

// L'appelant possède le résultat.
String *azur_rt_any_to_string(const char *file, int64_t line, int64_t column, const Any *any) {
    if (any_kind(any) != ANY_STRING) {
        raise_wrong_any(file, line, column, "string", any);
        return NULL;
    }
    retain(any->content);
    return any->string;
}

Dictionary *azur_rt_any_to_table(const char *file, int64_t line, int64_t column,
                                 const Any *any) {
    if (any_kind(any) != ANY_TABLE) {
        raise_wrong_any(file, line, column, "table", any);
        return NULL;
    }
    retain(any->content);
    return any->table;
}

int64_t azur_rt_any_length(const char *file, int64_t line, int64_t column, const Any *any) {
    AnyKind kind = any_kind(any);
    if (kind != ANY_STRING && kind != ANY_TABLE) {
        raise_wrong_any(file, line, column, "string ou table", any);
        return 0;
    }
    return kind == ANY_STRING ? any->string->length : any->table->length;
}

// À appeler avant azur_rt_any_is_string et azur_rt_any_key.
void azur_rt_any_check_key(const char *file, int64_t line, int64_t column, const Any *key) {
    AnyKind kind = any_kind(key);
    if (kind != ANY_STRING && kind != ANY_INT) {
        raise_wrong_any(file, line, column, "string ou int", key);
    }
}

bool azur_rt_any_is_string(const Any *any) {
    return any_kind(any) == ANY_STRING;
}

// La clé sous la forme qu'attendent les dictionnaires. Un texte n'est que prêté.
int64_t azur_rt_any_key(const Any *key) {
    return key->kind == ANY_STRING ? (int64_t)key->string : key->int_value;
}

// Compare sans arrondir l'int : au-delà de 2^53, tous n'existent pas en float.
static bool is_int_equal(int64_t integer, double real) {
    // Hors de ces bornes, le C ne sait pas convertir real en int64_t.
    return real >= -0x1p63 && real < 0x1p63 && (int64_t)real == integer &&
           (double)(int64_t)real == real;
}

// Comme en Lua : 1 == 1.0, et deux tables sont égales si c'est la même.
bool azur_rt_any_equal(const Any *left, const Any *right) {
    AnyKind kind = any_kind(left);
    if (kind == ANY_INT && any_kind(right) == ANY_FLOAT) {
        return is_int_equal(left->int_value, right->float_value);
    }
    if (kind == ANY_FLOAT && any_kind(right) == ANY_INT) {
        return is_int_equal(right->int_value, left->float_value);
    }
    if (kind != any_kind(right)) {
        return false;
    }
    switch (kind) {
    case ANY_NIL:
        return true;
    case ANY_INT:
        return left->int_value == right->int_value;
    case ANY_FLOAT:
        return left->float_value == right->float_value;
    case ANY_BOOL:
        return left->bool_value == right->bool_value;
    case ANY_STRING:
        return azur_rt_string_equal(left->string, right->string);
    case ANY_TABLE:
        return left->table == right->table;
    }
    return false;
}

String *azur_rt_any_type(const Any *any) {
    return copy_bytes(any_type_name(any), strlen(any_type_name(any)));
}

// Une table donne seulement « table ».
String *azur_rt_string_from_any(const Any *any) {
    switch (any_kind(any)) {
    case ANY_INT:
        return azur_rt_string_from_int(any->int_value);
    case ANY_FLOAT:
        return azur_rt_string_from_float(any->float_value);
    case ANY_BOOL:
        return azur_rt_string_from_bool(any->bool_value);
    case ANY_STRING:
        retain(any->content);
        return any->string;
    case ANY_NIL:
    case ANY_TABLE:
        break;
    }
    return azur_rt_any_type(any);
}

void azur_rt_print_any(const Any *any) {
    String *text = azur_rt_string_from_any(any);
    azur_rt_print_string(text);
    azur_rt_release(&text->object);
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

static String *copy_bytes(const char *bytes, size_t length) {
    String *string = new_string(length);
    memcpy(string->bytes, bytes, length);
    return string;
}

static String *copy_text(const char *text) {
    return copy_bytes(text, strlen(text));
}

// Copie un texte venu du C, qui reste à lui : Azur ne le libère jamais.
String *azur_rt_string_from_c(const char *text) {
    return text != NULL ? copy_text(text) : NULL;
}

// Bien plus rapide que snprintf, qui doit d'abord lire son format.
String *azur_rt_string_from_int(int64_t value) {
    char text[20]; // Le plus petit int a 19 chiffres et un signe.
    char *end = text + sizeof(text);
    char *start = end;
    // Sans signe, car l'opposé du plus petit int ne tient pas dans un int.
    uint64_t rest = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
    do {
        start--;
        *start = (char)('0' + rest % 10);
        rest /= 10;
    } while (rest > 0);
    if (value < 0) {
        start--;
        *start = '-';
    }
    return copy_bytes(start, (size_t)(end - start));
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

String *azur_rt_concatenate(const String **parts, int64_t count) {
    int64_t length = 0;
    for (int64_t i = 0; i < count; i++) {
        length += parts[i]->length;
    }
    String *result = new_string((size_t)length);
    char *end = result->bytes;
    for (int64_t i = 0; i < count; i++) {
        end = mempcpy(end, parts[i]->bytes, (size_t)parts[i]->length);
    }
    return result;
}

// --- Méthodes des textes ---

// Une position négative compte depuis la fin, comme en Lua : -1 est le dernier octet.
static int64_t absolute_position(const String *text, int64_t position) {
    return position >= 0 ? position : text->length + position + 1;
}

String *azur_rt_sub(const String *text, int64_t first, int64_t last) {
    first = absolute_position(text, first);
    last = absolute_position(text, last);
    if (first < 1) {
        first = 1;
    }
    if (last > text->length) {
        last = text->length;
    }
    size_t length = first <= last ? (size_t)(last - first + 1) : 0;
    return copy_bytes(length > 0 ? text->bytes + first - 1 : "", length);
}

// Renvoie 0 si searched est absent.
int64_t azur_rt_find(const String *text, const String *searched, int64_t start) {
    start = absolute_position(text, start);
    if (start < 1) {
        start = 1;
    }
    if (start > text->length + 1) {
        return 0;
    }
    const char *from = text->bytes + start - 1;
    const char *found = memmem(from, (size_t)(text->length - start + 1),
                               searched->bytes, (size_t)searched->length);
    return found != NULL ? found - text->bytes + 1 : 0;
}

// Renvoie -1 si cette position n'existe pas.
int64_t azur_rt_byte(const String *text, int64_t index) {
    index = absolute_position(text, index);
    if (index < 1 || index > text->length) {
        return -1;
    }
    return (unsigned char)text->bytes[index - 1];
}

// Ajoute un texte à la fin d'un tableau de string, qui le possède ensuite.
static void append_string(Array *array, String *string) {
    grow_array(array, sizeof(String *));
    ((String **)array->data)[array->length] = string;
    array->length++;
}

// Un séparateur vide coupe entre tous les octets, comme en Luau.
Array *azur_rt_split(const String *text, const String *separator) {
    Array *parts = azur_rt_new_array(0, sizeof(String *), true);
    const char *start = text->bytes;
    const char *end = text->bytes + text->length;
    if (separator->length == 0) {
        for (; start < end; start++) {
            append_string(parts, copy_bytes(start, 1));
        }
        return parts;
    }

    const char *found;
    while ((found = memmem(start, (size_t)(end - start), separator->bytes,
                           (size_t)separator->length)) != NULL) {
        append_string(parts, copy_bytes(start, (size_t)(found - start)));
        start = found + separator->length;
    }
    append_string(parts, copy_bytes(start, (size_t)(end - start)));
    return parts;
}

String *azur_rt_join(const Array *texts, const String *separator) {
    String **elements = (String **)texts->data;
    int64_t length = texts->length > 0 ? separator->length * (texts->length - 1) : 0;
    for (int64_t i = 0; i < texts->length; i++) {
        length += elements[i]->length;
    }

    String *result = new_string((size_t)length);
    char *end = result->bytes;
    for (int64_t i = 0; i < texts->length; i++) {
        if (i > 0) {
            end = mempcpy(end, separator->bytes, (size_t)separator->length);
        }
        end = mempcpy(end, elements[i]->bytes, (size_t)elements[i]->length);
    }
    return result;
}

// --- Texte vers nombre ---

#define SPACES " \t\r\n"

// Lit un nombre écrit seulement avec les caractères de allowed, entouré ou non d'espaces.
// strtoll et strtod acceptent aussi « 0x1F » ou « inf », qui n'existent pas en Azur : d'où
// ce contrôle. Renvoie le début du nombre, ou NULL si un autre caractère est présent.
static const char *number_start(const String *text, const char *allowed) {
    const char *start = text->bytes + strspn(text->bytes, SPACES);
    const char *end = start + strspn(start, allowed);
    end += strspn(end, SPACES);
    return end == text->bytes + text->length ? start : NULL;
}

// end est l'endroit où la lecture du nombre s'est arrêtée.
static bool is_whole_number(const char *start, const char *end) {
    return end != start && end[strspn(end, SPACES)] == '\0';
}

bool azur_rt_is_int(const String *text) {
    const char *start = number_start(text, "+-0123456789");
    if (start == NULL) {
        return false;
    }
    char *end;
    errno = 0;
    strtoll(start, &end, 10);
    return is_whole_number(start, end) && errno != ERANGE;
}

// text doit être accepté par azur_rt_is_int.
int64_t azur_rt_to_int(const String *text) {
    return strtoll(text->bytes, NULL, 10);
}

bool azur_rt_is_float(const String *text) {
    const char *start = number_start(text, "+-.eE0123456789");
    if (start == NULL) {
        return false;
    }
    char *end;
    double value = strtod(start, &end);
    return is_whole_number(start, end) && isfinite(value);
}

// text doit être accepté par azur_rt_is_float.
double azur_rt_to_float(const String *text) {
    return strtod(text->bytes, NULL);
}

// --- Entrées ---

String *azur_rt_read_line(void) {
    char *line = NULL;
    size_t capacity = 0;
    ssize_t length = getline(&line, &capacity, stdin);
    String *result = NULL;
    if (length >= 0) {
        if (length > 0 && line[length - 1] == '\n') {
            length--;
        }
        result = copy_bytes(line, (size_t)length);
    }
    free(line);
    return result;
}

// Rangés par main, car seule elle les reçoit.
static int argument_count;
static char **argument_texts;

Array *azur_rt_program_args(void) {
    Array *arguments = azur_rt_new_array(0, sizeof(String *), true);
    for (int i = 1; i < argument_count; i++) {
        append_string(arguments, copy_text(argument_texts[i]));
    }
    return arguments;
}

// --- Affichage ---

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

// --- Récursion infinie ---
// Chaque appel en cours occupe un peu de la pile, dont la taille est limitée. Quand elle
// est pleine, Linux envoie SIGSEGV. Un contrôle à chaque appel ralentirait fib(40) de
// 22 % : on intercepte donc ce signal, ce qui ne coûte rien.

// Adresse proche du début de la pile, qui grandit vers les adresses plus petites.
static char *stack_start;

// La pile est pleine : la fonction qui reçoit le signal a besoin de la sienne.
static char signal_stack[64 * 1024];

static bool is_stack_overflow(const char *address) {
    struct rlimit limit;
    if (getrlimit(RLIMIT_STACK, &limit) != 0 || limit.rlim_cur == RLIM_INFINITY) {
        return false;
    }
    // Marge des deux côtés : le système place aussi l'environnement dans la pile, et une
    // fonction peut écrire un peu au-delà de la fin.
    const int64_t margin = 8 * 1024 * 1024;
    int64_t distance = (stack_start - address) - (int64_t)limit.rlim_cur;
    return distance > -margin && distance < margin;
}

static void handle_segfault(int signal_number, siginfo_t *information, void *context) {
    (void)context;
    if (is_stack_overflow(information->si_addr)) {
        fflush(stdout); // Ce que print a déjà affiché ne doit pas être perdu.
        ssize_t written = write(STDERR_FILENO, STACK_MESSAGE, strlen(STACK_MESSAGE));
        (void)written; // Plus rien à faire si même stderr est fermé.
        _exit(EXIT_FAILURE);
    }
    // Faute d'une bibliothèque C : le programme plante normalement en revenant.
    signal(signal_number, SIG_DFL);
}

static void watch_stack(void) {
    stack_t stack = {.ss_sp = signal_stack, .ss_size = sizeof(signal_stack)};
    sigaltstack(&stack, NULL);
    struct sigaction action = {.sa_sigaction = handle_segfault,
                               .sa_flags = SA_SIGINFO | SA_ONSTACK};
    sigemptyset(&action.sa_mask);
    sigaction(SIGSEGV, &action, NULL);
}

// --- Démarrage ---

int main(int argc, char **argv) {
    char here;
    stack_start = &here;
    argument_count = argc;
    argument_texts = argv;
    watch_stack();
    azur_start();

    // printf garde le texte en attente : un disque plein ne se voit qu'ici.
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fputs(OUTPUT_MESSAGE, stderr);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
