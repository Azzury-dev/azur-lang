// Role: create, compare and free types.
// Receives: the tokens chosen by the parser.
// Produces: types described in types.h.

// Makes stpcpy visible.
#define _POSIX_C_SOURCE 200809L

#include "types.h"

#include "memory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const Type type_unknown = {.is_resolved = true, .kind = TYPE_UNKNOWN, .name = "?"};
const Type type_nothing = {.is_resolved = true, .kind = TYPE_NOTHING, .name = "?"};
const Type type_int = {.is_resolved = true, .kind = TYPE_INT, .name = "int"};
const Type type_float = {.is_resolved = true, .kind = TYPE_FLOAT, .name = "float"};
const Type type_bool = {.is_resolved = true, .kind = TYPE_BOOL, .name = "bool"};
const Type type_string = {.is_resolved = true, .kind = TYPE_STRING, .name = "string"};
const Type type_nil = {.is_resolved = true, .kind = TYPE_NIL, .name = "nil"};
// element is never modified: the conversion is safe.
const Type type_optional_string = {
    .is_resolved = true,
    .kind = TYPE_OPTIONAL, .name = "string?", .element = (Type *)&type_string};
const Type type_any = {.is_resolved = true, .kind = TYPE_ANY, .name = "any"};
const Type type_any_table = {
    .is_resolved = true,
    .kind = TYPE_DICTIONARY, .name = "any", .key = (Type *)&type_any,
    .element = (Type *)&type_any};

// name must be allocated: the list will free it.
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

// before and after surround the name of element, to form the name of the new type.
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
    bool needs_parentheses = element->kind == TYPE_FUNCTION;
    return new_derived(list, TYPE_OPTIONAL, element, token, needs_parentheses ? "(" : "",
                       needs_parentheses ? ")?" : "?");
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

Type *types_new_function(TypeList *list, Token token) {
    return new_type(list, TYPE_FUNCTION, NULL, token);
}

void types_add_parameter(Type *function, Type *parameter) {
    size_t count = function->parameter_count;
    Type **larger = allocate((count + 1) * sizeof(Type *));
    if (count > 0) {
        memcpy(larger, function->parameters, count * sizeof(Type *));
    }
    larger[count] = parameter;
    free(function->parameters);
    function->parameters = larger;
    function->parameter_count++;
}

void types_set_result(Type *function, Type *result) {
    function->element = result;
    const char *result_name = result != NULL ? result->name : "()";
    size_t size = strlen("() -> ") + strlen(result_name) + 1;
    for (size_t i = 0; i < function->parameter_count; i++) {
        size += strlen(function->parameters[i]->name) + strlen(", ");
    }
    char *name = allocate(size);
    char *end = stpcpy(name, "(");
    for (size_t i = 0; i < function->parameter_count; i++) {
        end = stpcpy(end, i > 0 ? ", " : "");
        end = stpcpy(end, function->parameters[i]->name);
    }
    stpcpy(stpcpy(end, ") -> "), result_name);
    function->name = name;
}

void types_free(TypeList *list) {
    while (list->first != NULL) {
        Type *next = list->first->next;
        free((char *)list->first->name);
        free(list->first->parameters);
        free(list->first);
        list->first = next;
    }
}

static bool same_function(const Type *left, const Type *right) {
    if (left->parameter_count != right->parameter_count) {
        return false;
    }
    for (size_t i = 0; i < left->parameter_count; i++) {
        if (!same_type(left->parameters[i], right->parameters[i])) {
            return false;
        }
    }
    return left->element != NULL && right->element != NULL
               ? same_type(left->element, right->element)
               : left->element == right->element;
}

bool same_type(const Type *left, const Type *right) {
    if (left->kind != right->kind) {
        return false;
    }
    if (left->kind == TYPE_UNKNOWN) {
        return true; // Faulty, already reported: its element or its key can be missing.
    }
    if (left->kind == TYPE_FUNCTION) {
        return same_function(left, right);
    }
    if (left->key != NULL && !same_type(left->key, right->key)) {
        return false;
    }
    if (left->element != NULL) {
        return same_type(left->element, right->element);
    }
    // NULL on both sides if it is not a struct.
    return left->structure == right->structure;
}
