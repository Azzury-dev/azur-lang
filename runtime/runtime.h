// Role: what the C files of the runtime share: the objects they create.
// Receives: nothing.
// Produces: the types String and Array, used by runtime.c and library.c.

#ifndef AZUR_RUNTIME_H
#define AZUR_RUNTIME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A counted object. references is the number of places that own it. A negative value
// marks a constant of the program, never counted nor freed. destroy releases the objects
// owned by this one with azur_rt_drop, or is NULL if it holds none. Those of structs are
// created by codegen.c.
typedef struct Object Object;
typedef void Destroy(Object *object, Object **dead);
struct Object {
    union {
        int64_t references;
        Object *next_dead; // Once dead: see azur_rt_drop.
    };
    Destroy *destroy;
};

// codegen.c creates constants of this shape (generate_string). bytes ends with a '\0',
// not counted in length, so that it also works as a C string.
typedef struct {
    Object object;
    int64_t length;
    char bytes[];
} String;

// Array. codegen.c reads these fields directly (array_layout).
typedef struct {
    Object object;
    int64_t length;
    int64_t capacity; // Number of elements reserved in data.
    char *data;       // The values, one after the other.
} Array;

Array *azur_rt_new_array(int64_t length, int64_t element_size, bool has_objects);

// New string, which the caller owns.
String *azur_rt_copy_bytes(const char *bytes, size_t length);

// Adds a string at the end of an array of string, which then owns it.
void azur_rt_append_string(Array *array, String *string);

#endif
