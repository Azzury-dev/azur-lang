// Rôle : créer, comparer et libérer les types.
// Reçoit : les jetons choisis par le parser.
// Produit : des types décrits dans types.h.

#include "types.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const Type type_unknown = {.kind = TYPE_UNKNOWN, .name = "?"};
const Type type_nothing = {.kind = TYPE_NOTHING, .name = "?"};
const Type type_int = {.kind = TYPE_INT, .name = "int"};
const Type type_float = {.kind = TYPE_FLOAT, .name = "float"};
const Type type_bool = {.kind = TYPE_BOOL, .name = "bool"};
const Type type_string = {.kind = TYPE_STRING, .name = "string"};

static void *allocate(size_t size) {
    void *memory = calloc(1, size);
    if (memory == NULL) {
        diagnostic_report_tool(DIAG_OUT_OF_MEMORY, NULL);
        exit(EXIT_FAILURE);
    }
    return memory;
}

// name doit être alloué : la liste le libérera.
static Type *new_type(TypeList *list, TypeKind kind, char *name, Token token) {
    Type *type = allocate(sizeof(Type));
    type->kind = kind;
    type->name = name;
    type->token = token;
    type->next = list->first;
    list->first = type;
    return type;
}

Type *types_new_named(TypeList *list, Token name) {
    char *text = allocate(name.length + 1);
    memcpy(text, name.start, name.length);
    return new_type(list, TYPE_NAMED, text, name);
}

void types_free(TypeList *list) {
    while (list->first != NULL) {
        Type *next = list->first->next;
        free((char *)list->first->name);
        free(list->first);
        list->first = next;
    }
}

bool same_type(const Type *left, const Type *right) {
    // structure vaut NULL des deux côtés pour les autres genres.
    return left->kind == right->kind && left->structure == right->structure;
}
