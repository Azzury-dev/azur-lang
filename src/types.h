// Role: describe Azur's types.
// Receives: the types written in the source, read by the parser.
// Produces: Types, which the checker completes and compares.
//
// Every type created goes into a TypeList, freed with the program: so a type can
// be shared without wondering who must free it.

#ifndef AZUR_TYPES_H
#define AZUR_TYPES_H

#include "lexer.h"

#include <stdbool.h>

typedef enum {
    TYPE_UNKNOWN, // Faulty and already reported: causes no other error.
    TYPE_NAMED,   // Written in the source, not yet checked: only name matters.
    TYPE_NOTHING, // Result of a function with no return type.
    TYPE_INT,
    TYPE_FLOAT,
    TYPE_BOOL,
    TYPE_STRING,
    TYPE_C_INT,    // C int, 32 bits. Only in an extern function.
    TYPE_C_STRING, // C char *. Only in an extern function.
    TYPE_C_POINTER, // Any other C address. Azur can only keep it and give it back to C.
    TYPE_NIL,      // The nil value, before we know which T? it becomes.
    TYPE_OPTIONAL, // T?: an element, or nil.
    TYPE_ARRAY,    // {T}: array of elements.
    TYPE_DICTIONARY, // {[K]: T}: keys, each with its element.
    TYPE_ANY,    // A value that carries its type, or nil.
    TYPE_STRUCT, // Table with fields, declared by "type".
    TYPE_ENUM,   // One of several cases, each with its values. Declared by "enum".
    TYPE_FUNCTION, // (P1, P2) -> R: function used as a value.
} TypeKind;

typedef struct Type Type;

typedef struct Field Field;
struct Field {
    Token name;
    Type *type;
    unsigned index; // Position in the struct, starting at 0.
    bool is_weak;   // Refers to a table without keeping it alive.
    Field *next;
};

// Declaration "type Name = { ... }", or "type Name = " followed by another type: an alias. Or
// "enum Name = { ... }", whose cases are structures too: their fields are the values they carry.
typedef struct Structure Structure;
struct Structure {
    Token name;
    bool is_exported;
    Type *alias;        // The type that it names, or NULL for a struct.
    bool is_resolving;  // [checker] Its alias is being resolved: coming back here is a cycle.
    Field *fields;
    Structure *cases;       // For an enum. Otherwise NULL.
    Structure *enumeration; // For a case: its enum. Otherwise NULL.
    unsigned index;         // For a case: its position in the enum, starting at 0.
    const Type *type;       // [checker] For an enum: the type of its values.
    bool is_searched;    // [checker] See may_hold_function.
    bool has_weak_users; // [checker] A weak field can refer to this struct.
    Structure *next;
    void *layout;  // [codegen] Its shape in memory.
    void *destroy; // [codegen] Function that frees its fields, or NULL.
    void *value;   // [codegen] For a case without values: the only object that represents it.
    void *text;    // [codegen] For an enum: the function that writes a value, or NULL.
};

struct Type {
    TypeKind kind;
    bool is_resolved; // [checker] What its names designate is known.
    const char *name; // As written in Azur, for messages.
    Token token;      // Where it is written, for error positions.
    Token module;     // For player.Player: player. Otherwise length 0.
    // For TYPE_OPTIONAL, TYPE_ARRAY and TYPE_DICTIONARY. For TYPE_FUNCTION, its result, or
    // NULL if it returns nothing.
    Type *element;
    Type *key;        // For TYPE_DICTIONARY.
    Type **parameters; // For TYPE_FUNCTION: list of parameter_count types.
    size_t parameter_count;
    Structure *structure; // [checker] For TYPE_STRUCT and TYPE_ENUM.
    Structure *alias; // [checker] The alias written here, or NULL. The rest is the real type.
    Type *next;       // Next type in the TypeList.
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
extern const Type type_any_table; // Dictionary held by an any: {[any]: any}.

// Type designated by a name, to be resolved by the checker.
Type *types_new_named(TypeList *list, Token name);

// Type of an imported module: module.name.
Type *types_new_imported(TypeList *list, Token module, Token name);

// element followed by "?".
Type *types_new_optional(TypeList *list, Type *element, Token token);

// element between braces.
Type *types_new_array(TypeList *list, Type *element, Token token);

// key between brackets, then element, the whole between braces.
Type *types_new_dictionary(TypeList *list, Type *key, Type *element, Token token);

// Function without parameters. result is NULL if it returns nothing.
Type *types_new_function(TypeList *list, Token token);
void types_add_parameter(Type *function, Type *parameter);
// To call last: only then does the function have its name.
void types_set_result(Type *function, Type *result);

// type is the name of an alias: makes it the same type as target. It keeps its name, unless
// target is as simple as int: the messages then explain how to convert it.
void types_follow_alias(Type *type, const Type *target);

// The enum that structure declares, or of which it is an alias once resolved. Otherwise NULL.
const Structure *types_enum_of(const Structure *structure);
// Has the enum a case that carries values?
bool types_carries_values(const Structure *enumeration);

void types_free(TypeList *list);

// Two types written in two places are two different objects: so they must be
// compared with this function and not with ==.
bool same_type(const Type *left, const Type *right);

#endif
