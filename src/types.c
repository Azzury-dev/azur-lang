// Rôle : créer, comparer et libérer les types.
// Reçoit : les jetons choisis par le parser.
// Produit : des types décrits dans types.h.

#include "types.h"

#include "memory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const Type type_unknown = {.kind = TYPE_UNKNOWN, .name = "?"};
const Type type_nothing = {.kind = TYPE_NOTHING, .name = "?"};
const Type type_int = {.kind = TYPE_INT, .name = "int"};
const Type type_float = {.kind = TYPE_FLOAT, .name = "float"};
const Type type_bool = {.kind = TYPE_BOOL, .name = "bool"};
const Type type_string = {.kind = TYPE_STRING, .name = "string"};
const Type type_nil = {.kind = TYPE_NIL, .name = "nil"};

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

Type *types_new_optional(TypeList *list, Type *element, Token token) {
    size_t length = strlen(element->name);
    char *text = allocate(length + 2);
    memcpy(text, element->name, length);
    text[length] = '?';
    Type *type = new_type(list, TYPE_OPTIONAL, text, token);
    type->element = element;
    return type;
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
    if (left->kind != right->kind) {
        return false;
    }
    if (left->element != NULL) {
        return same_type(left->element, right->element);
    }
    // NULL des deux côtés si ce n'est pas une struct.
    return left->structure == right->structure;
}
