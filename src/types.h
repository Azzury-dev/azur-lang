// Rôle : décrire les types d'Azur.
// Reçoit : les types écrits dans le source, lus par le parser.
// Produit : des Type, que le vérificateur complète et compare.
//
// Tous les types créés vont dans une TypeList, libérée avec le programme : on peut
// donc partager un type sans se demander qui doit le libérer.

#ifndef AZUR_TYPES_H
#define AZUR_TYPES_H

#include "lexer.h"

#include <stdbool.h>

typedef enum {
    TYPE_UNKNOWN, // Fautif et déjà signalé : ne provoque pas d'autre erreur.
    TYPE_NAMED,   // Écrit dans le source, pas encore vérifié : seul name compte.
    TYPE_NOTHING, // Résultat d'une fonction sans type de retour.
    TYPE_INT,
    TYPE_FLOAT,
    TYPE_BOOL,
    TYPE_STRING,
    TYPE_C_INT,    // int du C, 32 bits. Seulement dans une fonction extern.
    TYPE_C_STRING, // char * du C. Seulement dans une fonction extern.
    TYPE_NIL,      // La valeur nil, avant qu'on sache quel T? elle devient.
    TYPE_OPTIONAL, // T? : element, ou nil.
    TYPE_ARRAY,    // {T} : tableau d'elements.
    TYPE_DICTIONARY, // {[K]: T} : des key, chacune avec son element.
    TYPE_ANY,    // Une valeur qui porte son type, ou nil.
    TYPE_STRUCT, // Table avec des champs, déclarée par « type ».
} TypeKind;

typedef struct Type Type;

typedef struct Field Field;
struct Field {
    Token name;
    Type *type;
    unsigned index; // Rang dans la struct, à partir de 0.
    bool is_weak;   // Désigne une table sans la garder en vie.
    Field *next;
};

// Déclaration « type Nom = { ... } ».
typedef struct Structure Structure;
struct Structure {
    Token name;
    bool is_exported;
    Field *fields;
    bool has_weak_users; // [checker] Un champ weak peut désigner cette struct.
    Structure *next;
    void *layout;  // [codegen] Sa forme en mémoire.
    void *destroy; // [codegen] Fonction qui libère ses champs, ou NULL.
};

struct Type {
    TypeKind kind;
    const char *name; // Tel qu'on l'écrit en Azur, pour les messages.
    Token token;      // Où il est écrit, pour la position des erreurs.
    Token module;     // Pour joueur.Joueur : joueur. Sinon longueur 0.
    Type *element;    // Pour TYPE_OPTIONAL, TYPE_ARRAY et TYPE_DICTIONARY.
    Type *key;        // Pour TYPE_DICTIONARY.
    Structure *structure; // [checker] Pour TYPE_STRUCT.
    Type *next;       // Type suivant dans la TypeList.
};

typedef struct {
    Type *first;
} TypeList;

extern const Type type_unknown;
extern const Type type_nothing;
extern const Type type_int;
extern const Type type_float;
extern const Type type_bool;
extern const Type type_string;
extern const Type type_nil;
extern const Type type_optional_string;
extern const Type type_any;
extern const Type type_any_table; // Dictionnaire que contient un any : {[any]: any}.

// Type désigné par un nom, à résoudre par le vérificateur.
Type *types_new_named(TypeList *list, Token name);

// Type d'un module importé : module.name.
Type *types_new_imported(TypeList *list, Token module, Token name);

// element suivi de « ? ».
Type *types_new_optional(TypeList *list, Type *element, Token token);

// element entre accolades.
Type *types_new_array(TypeList *list, Type *element, Token token);

// key entre crochets, puis element, le tout entre accolades.
Type *types_new_dictionary(TypeList *list, Type *key, Type *element, Token token);

void types_free(TypeList *list);

// Deux types écrits à deux endroits sont deux objets différents : il faut donc les
// comparer avec cette fonction et non avec ==.
bool same_type(const Type *left, const Type *right);

#endif
