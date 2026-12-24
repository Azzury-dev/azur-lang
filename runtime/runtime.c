// Role: the C code present in every compiled Azur program.
// Receives: the calls produced by codegen.c.
// Produces: the output of print, the objects in memory, the strings, and the stop on an
//           error, with exit code 1.
//
// codegen.c declares some of these functions (declare_runtime), and prelude.azr the
// others: their parameters must stay identical on both sides.

// Makes the Linux functions visible: memmem, getline, sigaltstack...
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

// A struct that weak fields may point to has a third hidden field. Those fields do not hold
// its address but the address of weak, an object counted like the others, which forgets the
// struct when it is freed.
typedef struct Weak Weak;
typedef struct {
    Object object;
    Weak *weak; // NULL as long as no weak field has pointed to it.
} WeakTarget;

struct Weak {
    Object object;
    WeakTarget *target; // NULL once the struct is freed.
};

// Array. codegen.c reads these fields directly (array_layout).
typedef struct {
    Object object;
    int64_t length;
    int64_t capacity; // Number of elements reserved in data.
    char *data;       // The values, one after the other.
} Array;

// A dictionary key and its value.
typedef struct {
    int64_t key;   // The int, or the address of the String.
    int64_t value; // Large enough for every Azur type. Written by codegen.c.
    uint64_t hash;
    bool has_string_key;
    bool is_removed;
} Entry;

// Dictionary. entries keeps the insertion order. slots is used to find a key: start at the
// place given by its hash, and move forward until the key or an empty place is found.
// codegen.c reads length and additions directly (dictionary_layout).
typedef struct {
    Object object;
    int64_t length;      // Number of keys present.
    int64_t additions;   // Number of keys added since its creation.
    int64_t entry_count; // Used places in entries, removed keys included.
    int64_t capacity;    // Reserved places: 0 or a power of 2.
    Entry *entries;
    int64_t *slots; // 2 * capacity places: 0 if empty, otherwise the rank in entries plus 1.
    bool has_objects; // The values are objects.
} Dictionary;

// What an any holds. codegen.c does not read these fields itself. nil is the null address.
typedef enum { ANY_NIL, ANY_INT, ANY_FLOAT, ANY_BOOL, ANY_STRING, ANY_TABLE } AnyKind;

typedef struct {
    Object object;
    AnyKind kind;
    union {
        int64_t int_value;
        double float_value;
        bool bool_value;
        String *string;
        Dictionary *table; // Its values are Any.
        Object *content;   // string or table, either one.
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
int64_t azur_rt_string_compare(const String *left, const String *right);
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
bool azur_rt_any_is_true(const Any *any);
String *azur_rt_any_type(const Any *any);
String *azur_rt_string_from_any(const Any *any);
void azur_rt_print_any(const Any *any);

// Called by prelude.azr.
String *azur_rt_sub(const String *text, int64_t first, int64_t last);
int64_t azur_rt_find(const String *text, const String *searched, int64_t start);
Array *azur_rt_split(const String *text, const String *separator);
String *azur_rt_join(const Array *texts, const String *separator);
int64_t azur_rt_byte(const String *text, int64_t index);
String *azur_rt_upper(const String *text);
String *azur_rt_lower(const String *text);
String *azur_rt_char(int64_t byte);
String *azur_rt_format(double value, int64_t decimals);
bool azur_rt_is_int(const String *text);
int64_t azur_rt_to_int(const String *text);
bool azur_rt_is_float(const String *text);
double azur_rt_to_float(const String *text);
String *azur_rt_read_line(void);
Array *azur_rt_program_args(void);

// Produced by codegen.c: starts the Azur program.
void azur_start(void);

// --- Messages ---
// All the messages printed by a compiled program are here. Same format as those of the
// compiler, with the E02xx codes.

#define OVERFLOW_MESSAGE "overflow, the result does not fit in an int"
#define DIVISION_MESSAGE "division by zero"
#define STEP_MESSAGE "the step of a for cannot be 0"
#define CONVERSION_MESSAGE "this float does not fit in an int"
#define OUTSIDE_MESSAGE "index %" PRId64 " out of bounds (length %" PRId64 ")"
#define REMOVE_MESSAGE                                                              \
    "only the last element can be set to nil (index %" PRId64 ", length %" PRId64 ")"
#define C_INT_MESSAGE "this int does not fit in a c_int (32 bits)"
#define CONTRACT_MESSAGE "contract broken: "
#define ADDED_KEY_MESSAGE "key added to the dictionary while pairs was going through it"
#define ANY_MESSAGE "wrong type in an any: expected %s, got %s"
#define STACK_MESSAGE                                                               \
    "azur: error E0210: too many nested calls, probably an infinite recursion\n"
#define OUTPUT_MESSAGE "azur: error E0203: cannot write the output\n"
#define MEMORY_MESSAGE "azur: error E0206: out of memory\n"

// --- Errors ---

static String *copy_bytes(const char *bytes, size_t length);
static void *check_memory(void *memory);

// True between a catchable error and the end of the pcall that catches it. The generated
// code reads this variable after each call: if it is true, the current function releases its
// objects and returns to its caller at once.
bool azur_rt_has_failed;
static int64_t pcall_depth;   // Number of pcall in progress.
static String *error_message; // Only when azur_rt_has_failed is true.

// Returns to the caller if a pcall is in progress, otherwise stops the program.
static void raise_error(const char *file, int64_t line, int64_t column, const char *code,
                        const char *message, size_t length) {
    if (pcall_depth > 0) {
        error_message = copy_bytes(message, length);
        azur_rt_has_failed = true;
        return;
    }
    // What print has already written must appear before the error.
    fflush(stdout);
    fprintf(stderr, "%s:%" PRId64 ":%" PRId64 ": error %s: ", file, line, column, code);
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

// error("...") in the program.
void azur_rt_error(const char *file, int64_t line, int64_t column, const String *message) {
    raise_error(file, line, column, "E0211", message->bytes, (size_t)message->length);
}

// contract quotes the condition, for example "requires n > 0".
void azur_rt_contract(const char *file, int64_t line, int64_t column, const char *contract) {
    size_t length = strlen(CONTRACT_MESSAGE) + strlen(contract);
    char *message = check_memory(malloc(length + 1));
    strcpy(stpcpy(message, CONTRACT_MESSAGE), contract);
    raise_error(file, line, column, "E0212", message, length);
    free(message);
}

// format contains two %d: the index, then the length.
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

// The generated code calls the function between begin_pcall and end_pcall.
void azur_rt_begin_pcall(void) {
    pcall_depth++;
}

// Returns the error message, or NULL if everything went well.
String *azur_rt_end_pcall(void) {
    pcall_depth--;
    if (!azur_rt_has_failed) {
        return NULL;
    }
    azur_rt_has_failed = false;
    return error_message;
}

// --- Objects ---
// NULL represents nil: counting or releasing it is allowed and does nothing. codegen.c
// itself writes the functions that raise and lower the counter: they are the most called of
// all, and LLVM can then copy them where they are used.

// Returns memory, or stops the program if the allocation failed.
static void *check_memory(void *memory) {
    if (memory == NULL) {
        fflush(stdout);
        fputs(MEMORY_MESSAGE, stderr);
        exit(EXIT_FAILURE);
    }
    return memory;
}

// Memory is not initialized after the header. The object belongs to the caller.
Object *azur_rt_new_object(int64_t size, Destroy *destroy) {
    Object *object = check_memory(malloc((size_t)size));
    object->references = 1;
    object->destroy = destroy;
    return object;
}

// Gives back a reference. If it was the last one, the object joins the dead list instead of
// being freed right away. Otherwise, freeing a linked list of a million elements would make
// a million nested calls, and the stack would not be enough.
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

// Frees an object whose counter has just reached zero, and those that it was the only one
// to own.
void azur_rt_destroy(Object *object) {
    if (object->destroy == NULL) {
        free(object); // The most common case: a string, or a struct without objects.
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


// Like .release in codegen.c, for the places where speed does not matter.
void azur_rt_release(Object *object) {
    Object *dead = NULL;
    azur_rt_drop(object, &dead);
    if (dead != NULL) {
        azur_rt_destroy(dead);
    }
}

// Like .retain in codegen.c.
static void retain(Object *object) {
    if (object != NULL && object->references >= 0) {
        object->references++;
    }
}

// --- weak references ---

// What to store in a weak field to point to target. The caller owns it.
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

// What a weak field points to, or NULL. The struct is only borrowed.
WeakTarget *azur_rt_weak_target(const Weak *weak) {
    return weak != NULL ? weak->target : NULL;
}

// target is about to be freed: its weak fields will be nil. Same usage as azur_rt_drop.
void azur_rt_forget_target(WeakTarget *target, Object **dead) {
    if (target->weak != NULL) {
        target->weak->target = NULL;
        azur_rt_drop(&target->weak->object, dead);
    }
}

// --- Arrays ---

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

// The first length elements are to be filled by the caller.
Array *azur_rt_new_array(int64_t length, int64_t element_size, bool has_objects) {
    Destroy *destroy = has_objects ? destroy_array_of_objects : destroy_array;
    Array *array = (Array *)azur_rt_new_object(sizeof(Array), destroy);
    array->length = length;
    array->capacity = length;
    array->data = length > 0 ? check_memory(malloc((size_t)(length * element_size))) : NULL;
    return array;
}

// Guarantees room for one more value.
static void grow_array(Array *array, int64_t element_size) {
    if (array->length == array->capacity) {
        // Doubling avoids copying everything at each addition.
        array->capacity = array->capacity > 0 ? array->capacity * 2 : 4;
        size_t size = (size_t)(array->capacity * element_size);
        array->data = check_memory(realloc(array->data, size));
    }
}

// Adds an element filled with zeros at the end. index must be the index of that element: an
// array never has a hole.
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

// --- Dictionaries ---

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
    // Everything else is zero, except the header, already filled.
    Object header = dictionary->object;
    *dictionary = (Dictionary){.object = header, .has_objects = has_objects};
    return dictionary;
}

// Number that depends on the whole key, to spread the keys over slots.
static uint64_t hash_key(int64_t key, bool is_string) {
    uint64_t hash = 14695981039346656037u; // FNV-1a method, with its two constants.
    if (is_string) {
        const String *text = (const String *)key;
        for (int64_t i = 0; i < text->length; i++) {
            hash = (hash ^ (unsigned char)text->bytes[i]) * 1099511628211u;
        }
    } else {
        hash = (hash ^ (uint64_t)key) * 1099511628211u;
    }
    return hash ^ (hash >> 32); // slots only uses the low bits.
}

static bool has_key(const Entry *entry, int64_t key, bool is_string) {
    return entry->has_string_key == is_string &&
           (entry->key == key ||
            (is_string && azur_rt_string_equal((const String *)entry->key,
                                               (const String *)key)));
}

// Returns NULL if the key is missing.
static Entry *find_entry(const Dictionary *dictionary, int64_t key, bool is_string,
                         uint64_t hash) {
    if (dictionary->length == 0) {
        return NULL;
    }
    uint64_t mask = (uint64_t)dictionary->capacity * 2 - 1;
    // There is always an empty place, because slots is twice as large as entries.
    for (uint64_t slot = hash & mask; dictionary->slots[slot] != 0; slot = (slot + 1) & mask) {
        Entry *entry = &dictionary->entries[dictionary->slots[slot] - 1];
        if (entry->hash == hash && !entry->is_removed && has_key(entry, key, is_string)) {
            return entry;
        }
    }
    return NULL;
}

// Stores entry at the end of entries, where one place must remain.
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

// Makes room: forgets the removed keys, and reserves twice what is used.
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

// Address of the value, or NULL if the key is missing.
int64_t *azur_rt_dictionary_find(const Dictionary *dictionary, int64_t key, bool is_string) {
    Entry *entry = find_entry(dictionary, key, is_string, hash_key(key, is_string));
    return entry != NULL ? &entry->value : NULL;
}

// Address of the value, after adding the key if it is missing. A new value holds zeros,
// so nil. key stays with the caller: the dictionary counts it separately.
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

// Does nothing if the key is missing, as in Lua.
void azur_rt_dictionary_remove(Dictionary *dictionary, int64_t key, bool is_string) {
    Entry *entry = find_entry(dictionary, key, is_string, hash_key(key, is_string));
    if (entry == NULL) {
        return;
    }
    // The place stays used: a loop in progress thus keeps its position.
    entry->is_removed = true;
    dictionary->length--;
    if (entry->has_string_key) {
        azur_rt_release((Object *)entry->key);
    }
    if (dictionary->has_objects) {
        azur_rt_release((Object *)entry->value);
    }
}

// For pairs: gives the next key from position, which moves forward, or NULL at the end.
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

// Stores an any, owned by us. nil removes the key, as in Lua.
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

// Takes value from the caller. A string? may be nil.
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

// The caller owns the result.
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
        raise_wrong_any(file, line, column, "string or table", any);
        return 0;
    }
    return kind == ANY_STRING ? any->string->length : any->table->length;
}

// To be called before azur_rt_any_is_string and azur_rt_any_key.
void azur_rt_any_check_key(const char *file, int64_t line, int64_t column, const Any *key) {
    AnyKind kind = any_kind(key);
    if (kind != ANY_STRING && kind != ANY_INT) {
        raise_wrong_any(file, line, column, "string or int", key);
    }
}

bool azur_rt_any_is_string(const Any *any) {
    return any_kind(any) == ANY_STRING;
}

// The key in the form that dictionaries expect. A string is only borrowed.
int64_t azur_rt_any_key(const Any *key) {
    return key->kind == ANY_STRING ? (int64_t)key->string : key->int_value;
}

// Compares without rounding the int: beyond 2^53, not all of them exist as a float.
static bool is_int_equal(int64_t integer, double real) {
    // Outside these bounds, C cannot convert real to int64_t.
    return real >= -0x1p63 && real < 0x1p63 && (int64_t)real == integer &&
           (double)(int64_t)real == real;
}

// As in Lua: 1 == 1.0, and two tables are equal if they are the same one.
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

// For x or value: as in Lua, only nil and false give value.
bool azur_rt_any_is_true(const Any *any) {
    return any != NULL && (any->kind != ANY_BOOL || any->bool_value);
}

String *azur_rt_any_type(const Any *any) {
    return copy_bytes(any_type_name(any), strlen(any_type_name(any)));
}

// A table only gives "table".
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

// --- Text of a float ---

#define FLOAT_TEXT_SIZE 32

// Writes value with 15 to 17 digits, without losing information: reading the text back
// gives exactly the same value.
static void format_float(double value, char text[FLOAT_TEXT_SIZE]) {
    if (isnan(value)) {
        // printf would sometimes write "-nan", a sign that has no meaning here.
        strcpy(text, "nan");
        return;
    }

    // 15 digits are often enough, 17 always are.
    for (int digits = 15; digits <= 17; digits++) {
        snprintf(text, FLOAT_TEXT_SIZE, "%.*g", digits, value);
        if (strtod(text, NULL) == value) {
            break;
        }
    }
    // "3" would read as an int. "inf" and "1e+20" do not have this problem.
    if (strspn(text, "-0123456789") == strlen(text)) {
        strcat(text, ".0");
    }
}

// --- Strings ---

// bytes is to be filled by the caller, except the final '\0'.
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

// Copies a string coming from C, which keeps it: Azur never frees it.
String *azur_rt_string_from_c(const char *text) {
    return text != NULL ? copy_text(text) : NULL;
}

// Much faster than snprintf, which must first read its format.
String *azur_rt_string_from_int(int64_t value) {
    char text[20]; // The smallest int has 19 digits and a sign.
    char *end = text + sizeof(text);
    char *start = end;
    // Unsigned, because the opposite of the smallest int does not fit in an int.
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

// Byte by byte, like strcmp: negative if left comes first. For UTF-8, it is the order of the
// characters.
int64_t azur_rt_string_compare(const String *left, const String *right) {
    int64_t shortest = left->length < right->length ? left->length : right->length;
    int order = memcmp(left->bytes, right->bytes, (size_t)shortest);
    return order != 0 ? order : left->length - right->length;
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

// --- String methods ---

// A negative position counts from the end, as in Lua: -1 is the last byte.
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

// Returns 0 if searched is not found.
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

// Returns -1 if this position does not exist.
int64_t azur_rt_byte(const String *text, int64_t index) {
    index = absolute_position(text, index);
    if (index < 1 || index > text->length) {
        return -1;
    }
    return (unsigned char)text->bytes[index - 1];
}

// Adds difference to each byte between first and last: from 'a' to 'A', for example.
static String *shift_bytes(const String *text, char first, char last, int difference) {
    String *result = copy_bytes(text->bytes, (size_t)text->length);
    for (int64_t i = 0; i < result->length; i++) {
        char byte = result->bytes[i];
        if (byte >= first && byte <= last) {
            result->bytes[i] = (char)(byte + difference);
        }
    }
    return result;
}

String *azur_rt_upper(const String *text) {
    return shift_bytes(text, 'a', 'z', 'A' - 'a');
}

String *azur_rt_lower(const String *text) {
    return shift_bytes(text, 'A', 'Z', 'a' - 'A');
}

String *azur_rt_char(int64_t byte) {
    char text = (char)byte;
    return copy_bytes(&text, 1);
}

String *azur_rt_format(double value, int64_t decimals) {
    // The largest float has 309 digits, and prelude.azr allows 100 decimals.
    char text[512];
    snprintf(text, sizeof(text), "%.*f", (int)decimals, value);
    return copy_text(text);
}

// Adds a string at the end of an array of string, which then owns it.
static void append_string(Array *array, String *string) {
    grow_array(array, sizeof(String *));
    ((String **)array->data)[array->length] = string;
    array->length++;
}

// An empty separator cuts between all the bytes, as in Luau.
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

// --- String to number ---

#define SPACES " \t\r\n"

// Reads a number written only with the characters of allowed, with or without spaces around
// it. strtoll and strtod also accept "0x1F" or "inf", which do not exist in Azur: hence
// this check. Returns the start of the number, or NULL if another character is present.
static const char *number_start(const String *text, const char *allowed) {
    const char *start = text->bytes + strspn(text->bytes, SPACES);
    const char *end = start + strspn(start, allowed);
    end += strspn(end, SPACES);
    return end == text->bytes + text->length ? start : NULL;
}

// end is where the reading of the number stopped.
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

// text must be accepted by azur_rt_is_int.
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

// text must be accepted by azur_rt_is_float.
double azur_rt_to_float(const String *text) {
    return strtod(text->bytes, NULL);
}

// --- Input ---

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

// Stored by main, because only main receives them.
static int argument_count;
static char **argument_texts;

Array *azur_rt_program_args(void) {
    Array *arguments = azur_rt_new_array(0, sizeof(String *), true);
    for (int i = 1; i < argument_count; i++) {
        append_string(arguments, copy_text(argument_texts[i]));
    }
    return arguments;
}

// --- Output ---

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

// --- Infinite recursion ---
// Each call in progress takes a bit of the stack, whose size is limited. When it is full,
// Linux sends SIGSEGV. A check at each call would slow fib(40) down by 22 %: so we catch
// this signal instead, which costs nothing.

// Address close to the start of the stack, which grows towards smaller addresses.
static char *stack_start;

// The stack is full: the function that receives the signal needs its own.
static char signal_stack[64 * 1024];

static bool is_stack_overflow(const char *address) {
    struct rlimit limit;
    if (getrlimit(RLIMIT_STACK, &limit) != 0 || limit.rlim_cur == RLIM_INFINITY) {
        return false;
    }
    // Margin on both sides: the system also puts the environment in the stack, and a function
    // may write slightly beyond the end.
    const int64_t margin = 8 * 1024 * 1024;
    int64_t distance = (stack_start - address) - (int64_t)limit.rlim_cur;
    return distance > -margin && distance < margin;
}

static void handle_segfault(int signal_number, siginfo_t *information, void *context) {
    (void)context;
    if (is_stack_overflow(information->si_addr)) {
        fflush(stdout); // What print has already written must not be lost.
        ssize_t written = write(STDERR_FILENO, STACK_MESSAGE, strlen(STACK_MESSAGE));
        (void)written; // Nothing more to do if even stderr is closed.
        _exit(EXIT_FAILURE);
    }
    // Fault of a C library: the program crashes normally on return.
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

// --- Start ---

int main(int argc, char **argv) {
    char here;
    stack_start = &here;
    argument_count = argc;
    argument_texts = argv;
    watch_stack();
    azur_start();

    // printf keeps the text waiting: a full disk only shows up here.
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fputs(OUTPUT_MESSAGE, stderr);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
