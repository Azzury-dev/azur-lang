// Role: what the C files of the runtime share: the objects they create.
// Receives: nothing.
// Produces: the types String and Array, and the state of errors.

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

// Memory is not initialized after the header. The object belongs to the caller.
Object *azur_rt_new_object(int64_t size, Destroy *destroy);
void azur_rt_retain(Object *object);
void azur_rt_release(Object *object);
void azur_rt_drop(Object *object, Object **dead); // For a function of the Destroy type.
void azur_rt_out_of_memory(void);

// True between a catchable error and the end of the pcall that catches it. The generated
// code reads this variable after each call: if it is true, the current function releases its
// objects and returns to its caller at once.
extern bool azur_rt_has_failed;

// Only when azur_rt_has_failed is true.
typedef struct {
    String *message;
    bool is_cancelled; // An abandoned coroutine is leaving its functions: see coroutine.c.
} ErrorState;
extern ErrorState azur_rt_error_state;
extern int64_t azur_rt_pcall_depth; // Number of pcall in progress.

Array *azur_rt_new_array(int64_t length, int64_t element_size, bool has_objects);

// New string, which the caller owns.
String *azur_rt_copy_bytes(const char *bytes, size_t length);

// Adds a string at the end of an array of string, which then owns it.
void azur_rt_append_string(Array *array, String *string);

// Bytes that arrive little by little. Starts with zeros. To free with free(buffer.bytes).
typedef struct {
    char *bytes;
    size_t length;
    size_t capacity;
} Buffer;
void azur_rt_buffer_add(Buffer *buffer, const char *bytes, size_t length);

#endif
