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
// element n'est jamais modifié : la conversion est sans danger.
const Type type_optional_string = {
    .kind = TYPE_OPTIONAL, .name = "string?", .element = (Type *)&type_string};
const Type type_any = {.kind = TYPE_ANY, .name = "any"};
const Type type_any_table = {.kind = TYPE_DICTIONARY, .name = "any",
                             .key = (Type *)&type_any, .element = (Type *)&type_any};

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

Type *types_new_imported(TypeList *list, Token module, Token name) {
    size_t size = module.length + 1 + name.length + 1;
    char *text = allocate(size);
    snprintf(text, size, "%.*s.%.*s", (int)module.length, module.start, (int)name.length,
             name.start);
    Type *type = new_type(list, TYPE_NAMED, text, name);
    type->module = module;
    return type;
}

// before et after entourent le nom de element, pour former celui du nouveau type.
static Type *new_derived(TypeList *list, TypeKind kind, Type *element, Token token,
                         const char *before, const char *after) {
    size_t size = strlen(before) + strlen(element->name) + strlen(after) + 1;
    char *text = allocate(size);
    snprintf(text, size, "%s%s%s", before, element->name, after);
    Type *type = new_type(list, kind, text, token);
    type->element = element;
    return type;
}

Type *types_new_optional(TypeList *list, Type *element, Token token) {
    return new_derived(list, TYPE_OPTIONAL, element, token, "", "?");
}

Type *types_new_array(TypeList *list, Type *element, Token token) {
    return new_derived(list, TYPE_ARRAY, element, token, "{", "}");
}

Type *types_new_dictionary(TypeList *list, Type *key, Type *element, Token token) {
    size_t size = strlen("{[]: }") + strlen(key->name) + strlen(element->name) + 1;
    char *text = allocate(size);
    snprintf(text, size, "{[%s]: %s}", key->name, element->name);
    Type *type = new_type(list, TYPE_DICTIONARY, text, token);
    type->key = key;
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
    if (left->key != NULL && !same_type(left->key, right->key)) {
        return false;
    }
    if (left->element != NULL) {
        return same_type(left->element, right->element);
    }
    // NULL des deux côtés si ce n'est pas une struct.
    return left->structure == right->structure;
}
