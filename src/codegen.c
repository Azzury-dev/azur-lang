// Role: fourth step, translate the tree into machine code with LLVM.
// Receives: a program accepted by the checker.
// Produces: an object file, or the LLVM code as text.
//
// LLVM stores code in blocks: runs of statements without jumps, ended by a
// branch or a return. The "builder" adds each new statement at the end of the current
// block. So if, while, and, or and the error checks create blocks, then move the builder.
//
// Each variable has a slot in memory, read and written at each use.
// This is simple, and the optimizer later turns them into registers.
//
// Memory: a string or a table is a counted object. Its count is the number of places
// that own it, and it is freed at zero. Three rules are enough:
// 1. Reading a variable of the function borrows its object: the count is not touched, since
//    the variable cannot change while an expression is computed. This is not true for a
//    variable shared with an anonymous function (is_shared): it is read like a field.
// 2. Any other expression gives an owned object: whoever uses it must store it or
//    release it. generate_operand and release_operand take care of this. A field, an
//    element or a file local is also borrowed if nothing can change it before it is used.
// 3. Storing or returning an object requires owning it (generate_owned). A variable
//    releases its own at the end of its block, including on a return or a break.
// The arguments of a function are borrowed by it during the call.

#include "codegen.h"

#include "memory.h"

#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Error.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Transforms/PassBuilder.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Object owned during a computation, not yet in a variable.
typedef struct Held Held;
struct Held {
    LLVMValueRef object;
    Held *previous;
    LLVMBasicBlockRef failure; // See failure_block.
};

// What break and continue must know about the loop they are in.
typedef struct {
    LLVMBasicBlockRef end;  // Where a break goes. NULL outside a loop.
    LLVMBasicBlockRef next; // Where a continue goes.
    Variable *variables;    // Those that stay visible afterwards.
} Loop;

typedef struct {
    LLVMContextRef context;
    LLVMModuleRef module; // All the code of the program.
    LLVMBuilderRef builder;
    LLVMTypeRef int_type;
    LLVMTypeRef float_type;
    LLVMTypeRef c_int_type;
    LLVMTypeRef bool_type;
    LLVMTypeRef nothing_type;
    LLVMTypeRef object_type; // Address of a counted object.
    LLVMTypeRef array_layout; // Array in runtime.c.
    LLVMTypeRef dictionary_layout; // Start of Dictionary in runtime.c.
    LLVMValueRef function;  // Function being translated.
    Function *source;       // The same one in the tree.
    bool checks_contracts;  // False with --release.
    Loop loop;                  // The innermost one.
    Variable *variables;        // Visible variables, the most recent first.
    LLVMValueRef old_value;     // For EXPRESSION_OLD_VALUE: owned, and read only once.
    Held *held;                 // Objects owned by the current computation.
    LLVMBasicBlockRef failure;  // Block of failure_block that returns to the caller.
    bool has_pcall;             // See Program.
    bool has_callbacks;         // See Program.
    LLVMValueRef file_name; // For runtime errors.
    // Functions of runtime.c.
    LLVMValueRef print_int;
    LLVMValueRef print_float;
    LLVMValueRef print_bool;
    LLVMValueRef print_string;
    LLVMValueRef string_from_int;
    LLVMValueRef string_from_float;
    LLVMValueRef string_from_bool;
    LLVMValueRef string_length;
    LLVMValueRef string_equal;
    LLVMValueRef optional_string_equal;
    LLVMValueRef string_compare;
    LLVMValueRef string_from_c;
    LLVMValueRef concatenate;
    LLVMValueRef retain; // Written by generate_counting.
    LLVMValueRef release;
    LLVMValueRef destroy;
    LLVMValueRef cold_release; // Does the same as release, without being copied inline.
    LLVMValueRef drop;
    LLVMValueRef destroy_box; // Written by generate_box_destroy.
    LLVMValueRef weak_from;
    LLVMValueRef weak_target;
    LLVMValueRef forget_target;
    LLVMValueRef new_object;
    LLVMValueRef new_array;
    LLVMValueRef array_append;
    LLVMValueRef array_remove;
    LLVMValueRef new_dictionary;
    LLVMValueRef dictionary_find;
    LLVMValueRef dictionary_add;
    LLVMValueRef dictionary_remove;
    LLVMValueRef dictionary_next;
    LLVMValueRef added_key_error;
    LLVMValueRef set_any;
    LLVMValueRef any_from_int;
    LLVMValueRef any_from_float;
    LLVMValueRef any_from_bool;
    LLVMValueRef any_from_string;
    LLVMValueRef any_from_table;
    LLVMValueRef any_from_key;
    LLVMValueRef any_to_int;
    LLVMValueRef any_to_float;
    LLVMValueRef any_to_bool;
    LLVMValueRef any_to_string;
    LLVMValueRef any_to_table;
    LLVMValueRef any_length;
    LLVMValueRef any_check_key;
    LLVMValueRef any_is_string;
    LLVMValueRef any_key;
    LLVMValueRef any_equal;
    LLVMValueRef any_is_true;
    LLVMValueRef any_type;
    LLVMValueRef string_from_any;
    LLVMValueRef print_any;
    LLVMValueRef overflow_error;
    LLVMValueRef division_error;
    LLVMValueRef step_error;
    LLVMValueRef conversion_error;
    LLVMValueRef outside_error;
    LLVMValueRef c_int_error;
    LLVMValueRef user_error;
    LLVMValueRef contract_error;
    LLVMValueRef has_failed; // Variable of runtime.c, true during an error.
    LLVMValueRef begin_pcall;
    LLVMValueRef end_pcall;
} Codegen;

// --- Tools ---

// True for the types represented by the address of a counted object.
static bool is_counted(const Type *type) {
    if (type->kind == TYPE_OPTIONAL) {
        return is_counted(type->element);
    }
    return type->kind == TYPE_STRING || type->kind == TYPE_STRUCT ||
           type->kind == TYPE_ARRAY || type->kind == TYPE_DICTIONARY ||
           type->kind == TYPE_ANY || type->kind == TYPE_FUNCTION || type->kind == TYPE_ENUM;
}

// A counted T? is the address of the object, or the null address for nil. The others
// need a bool next to the value: true if it exists.
static LLVMTypeRef optional_type(const Codegen *codegen, LLVMTypeRef element) {
    LLVMTypeRef types[] = {codegen->bool_type, element};
    return LLVMStructTypeInContext(codegen->context, types, 2, false);
}

static LLVMTypeRef llvm_type(const Codegen *codegen, const Type *type) {
    switch (type->kind) {
    case TYPE_INT:
        return codegen->int_type;
    case TYPE_FLOAT:
        return codegen->float_type;
    case TYPE_BOOL:
        return codegen->bool_type;
    case TYPE_STRING:
    case TYPE_STRUCT:
    case TYPE_ENUM:
    case TYPE_ARRAY:
    case TYPE_DICTIONARY:
    case TYPE_ANY:
    case TYPE_FUNCTION:
        return codegen->object_type;
    case TYPE_OPTIONAL:
        return is_counted(type)
                   ? codegen->object_type
                   : optional_type(codegen, llvm_type(codegen, type->element));
    case TYPE_NIL:
    case TYPE_C_STRING:
    case TYPE_C_POINTER:
        return codegen->object_type;
    case TYPE_C_INT:
        return codegen->c_int_type;
    case TYPE_NOTHING:
        break;
    case TYPE_NAMED:
    case TYPE_UNKNOWN: // Impossible after the checker.
        break;
    }
    return codegen->nothing_type;
}

static LLVMValueRef int_constant(const Codegen *codegen, int64_t value) {
    return LLVMConstInt(codegen->int_type, (unsigned long long)value, true);
}

static LLVMBasicBlockRef new_block(const Codegen *codegen, const char *name) {
    return LLVMAppendBasicBlockInContext(codegen->context, codegen->function, name);
}

static void continue_in(const Codegen *codegen, LLVMBasicBlockRef block) {
    LLVMPositionBuilderAtEnd(codegen->builder, block);
}

static LLVMBasicBlockRef current_block(const Codegen *codegen) {
    return LLVMGetInsertBlock(codegen->builder);
}

// True if the current block already ends with a return or a jump. LLVM refuses any
// statement after that.
static bool block_is_finished(const Codegen *codegen) {
    return LLVMGetBasicBlockTerminator(current_block(codegen)) != NULL;
}

static LLVMValueRef call_function(const Codegen *codegen, LLVMValueRef function,
                                  LLVMValueRef *arguments, unsigned count) {
    // For a function without a result, LLVM ignores this empty name.
    return LLVMBuildCall2(codegen->builder, LLVMGlobalGetValueType(function),
                          function, arguments, count, "");
}

// --- Reference counting ---

static void retain(const Codegen *codegen, LLVMValueRef object) {
    call_function(codegen, codegen->retain, &object, 1);
}

static void release(const Codegen *codegen, LLVMValueRef object) {
    call_function(codegen, codegen->release, &object, 1);
}

// Starts a function that adds change to the count of an object, if it has one: not nil,
// not a constant string. Leaves the builder after the addition, whose result is returned in
// count. The returned block is the exit one, still empty.
static LLVMBasicBlockRef begin_counting(Codegen *codegen, const char *name, int64_t change,
                                        LLVMValueRef *count) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMTypeRef type =
        LLVMFunctionType(codegen->nothing_type, &codegen->object_type, 1, false);
    codegen->function = LLVMAddFunction(codegen->module, name, type);
    LLVMSetLinkage(codegen->function, LLVMInternalLinkage);
    const char *inlined = "alwaysinline"; // A call would cost more than the addition.
    unsigned kind = LLVMGetEnumAttributeKindForName(inlined, strlen(inlined));
    LLVMAddAttributeAtIndex(codegen->function, LLVMAttributeFunctionIndex,
                            LLVMCreateEnumAttribute(codegen->context, kind, 0));

    LLVMValueRef object = LLVMGetParam(codegen->function, 0);
    LLVMBasicBlockRef entry = new_block(codegen, "entry");
    LLVMBasicBlockRef not_nil = new_block(codegen, "not_nil");
    LLVMBasicBlockRef counted = new_block(codegen, "counted");
    LLVMBasicBlockRef end = new_block(codegen, "end");
    continue_in(codegen, entry);
    LLVMBuildCondBr(builder, LLVMBuildIsNull(builder, object, "is_nil"), end, not_nil);

    // The count is at the very start of the object: they have the same address.
    continue_in(codegen, not_nil);
    LLVMValueRef old = LLVMBuildLoad2(builder, codegen->int_type, object, "references");
    LLVMValueRef is_constant =
        LLVMBuildICmp(builder, LLVMIntSLT, old, int_constant(codegen, 0), "is_constant");
    LLVMBuildCondBr(builder, is_constant, end, counted);

    continue_in(codegen, counted);
    *count = LLVMBuildAdd(builder, old, int_constant(codegen, change), "references");
    LLVMBuildStore(builder, *count, object);
    return end;
}

// Writes retain and release in LLVM rather than in runtime.c: they are the most called
// functions of all, and this way LLVM can copy them inline where they are used.
static void generate_counting(Codegen *codegen) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef count;
    LLVMBasicBlockRef end = begin_counting(codegen, ".retain", 1, &count);
    LLVMBuildBr(builder, end);
    continue_in(codegen, end);
    LLVMBuildRetVoid(builder);
    codegen->retain = codegen->function;

    end = begin_counting(codegen, ".release", -1, &count);
    LLVMBasicBlockRef dead = new_block(codegen, "dead");
    LLVMValueRef is_dead =
        LLVMBuildICmp(builder, LLVMIntEQ, count, int_constant(codegen, 0), "is_dead");
    LLVMBuildCondBr(builder, is_dead, dead, end);
    continue_in(codegen, dead);
    LLVMValueRef object = LLVMGetParam(codegen->function, 0);
    call_function(codegen, codegen->destroy, &object, 1);
    LLVMBuildBr(builder, end);
    continue_in(codegen, end);
    LLVMBuildRetVoid(builder);
    codegen->release = codegen->function;
}

// True if this value becomes an any, or the opposite: this creates a new object, or
// extracts one.
static bool converts_any(const Expression *expression) {
    return expression->converted != NULL && (expression->converted->kind == TYPE_ANY ||
                                             expression->type->kind == TYPE_ANY);
}

// Rule 1: only reading a variable of the function always borrows its object. A file
// local, or a shared variable, can be changed by any called function.
static bool reads_variable(const Expression *expression) {
    return expression->kind == EXPRESSION_VARIABLE && !expression->variable->is_global &&
           !expression->variable->is_shared && !converts_any(expression);
}

// The list of variables goes on with those of the outer functions, then the file locals.
static bool is_in_function(const Codegen *codegen, const Variable *variable) {
    return variable != NULL && !variable->is_global && variable->owner == codegen->source;
}

static bool owns_object(const Variable *variable) {
    return !variable->is_lent && (variable->is_shared || is_counted(variable->type));
}

// What variable must release at the end of its block. It must own an object.
static LLVMValueRef load_owned_object(const Codegen *codegen, const Variable *variable) {
    return variable->is_shared
               ? variable->box
               : LLVMBuildLoad2(codegen->builder, codegen->object_type, variable->storage,
                                "object");
}

// Releases the objects of the variables declared since outer, which stays intact. NULL
// means all those of the function.
static void release_variables(const Codegen *codegen, const Variable *outer) {
    for (const Variable *variable = codegen->variables;
         variable != outer && is_in_function(codegen, variable);
         variable = variable->previous) {
        if (owns_object(variable)) {
            release(codegen, load_owned_object(codegen, variable));
        }
    }
}

// To call for any owned object while code that can fail runs: an error will release
// it. Each hold has its let_go, in reverse order.
static void hold(Codegen *codegen, LLVMValueRef object) {
    Held *held = allocate(sizeof(Held));
    held->object = object;
    held->previous = codegen->held;
    codegen->held = held;
}

static void let_go(Codegen *codegen) {
    Held *held = codegen->held;
    codegen->held = held->previous;
    free(held);
}

// Stores value, which we own, in place of the old value.
static void replace_value(Codegen *codegen, const Type *type, LLVMValueRef address,
                          LLVMValueRef value) {
    if (!is_counted(type)) {
        LLVMBuildStore(codegen->builder, value, address);
        return;
    }
    LLVMValueRef old = LLVMBuildLoad2(codegen->builder, codegen->object_type,
                                      address, "old");
    LLVMBuildStore(codegen->builder, value, address);
    release(codegen, old);
}

// C string, ended by a '\0', for the functions of runtime.c.
static LLVMValueRef c_text_constant(Codegen *codegen, const char *text) {
    LLVMValueRef bytes =
        LLVMConstStringInContext2(codegen->context, text, strlen(text), false);
    LLVMValueRef global = LLVMAddGlobal(codegen->module, LLVMTypeOf(bytes), ".c_text");
    LLVMSetInitializer(global, bytes);
    LLVMSetGlobalConstant(global, true);
    LLVMSetLinkage(global, LLVMPrivateLinkage);
    return global;
}

// --- Structs and enums ---

// In memory, a struct starts like Object in runtime.c: the count and the destroy
// function. Its fields come next, after the hidden weak field (WeakTarget) if a weak
// field can point to it. The case of an enum is the same, with its number in the place of the
// weak field: a weak field never points to an enum.
#define HEADER_FIELDS 2
#define WEAK_FIELD HEADER_FIELDS
#define CASE_NUMBER HEADER_FIELDS

static unsigned first_field(const Structure *structure) {
    bool has_hidden_field = structure->has_weak_users || structure->enumeration != NULL;
    return has_hidden_field ? HEADER_FIELDS + 1 : HEADER_FIELDS;
}

static LLVMValueRef field_address(const Codegen *codegen, const Structure *structure,
                                  LLVMValueRef object, const Field *field) {
    return LLVMBuildStructGEP2(codegen->builder, structure->layout, object,
                               first_field(structure) + field->index, "field");
}

static LLVMTypeRef struct_layout(const Codegen *codegen, const Structure *structure) {
    unsigned count = first_field(structure);
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        count++;
    }
    LLVMTypeRef *types = allocate(count * sizeof(LLVMTypeRef));
    types[0] = codegen->int_type;
    types[1] = codegen->object_type;
    if (structure->has_weak_users) {
        types[WEAK_FIELD] = codegen->object_type;
    }
    if (structure->enumeration != NULL) {
        types[CASE_NUMBER] = codegen->int_type;
    }
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        types[first_field(structure) + field->index] = llvm_type(codegen, field->type);
    }
    LLVMTypeRef layout = LLVMStructTypeInContext(codegen->context, types, count, false);
    free(types);
    return layout;
}

static bool needs_destroy(const Structure *structure) {
    if (structure->has_weak_users) {
        return true;
    }
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        if (is_counted(field->type)) {
            return true;
        }
    }
    return false;
}

// Starts a function of the Destroy type of runtime.c, which releases what an object holds:
// void destroy(Object *object, Object **dead). The code that follows goes in it.
static LLVMValueRef start_destroy(Codegen *codegen, const char *name) {
    LLVMTypeRef parameters[] = {codegen->object_type, codegen->object_type};
    LLVMTypeRef type = LLVMFunctionType(codegen->nothing_type, parameters, 2, false);
    LLVMValueRef function = LLVMAddFunction(codegen->module, name, type);
    LLVMSetLinkage(function, LLVMInternalLinkage);
    continue_in(codegen, LLVMAppendBasicBlockInContext(codegen->context, function, "entry"));
    return function;
}

// In the function destroy, releases the object stored at address.
static void drop_at(Codegen *codegen, LLVMValueRef destroy, LLVMValueRef address) {
    LLVMValueRef object = LLVMBuildLoad2(codegen->builder, codegen->object_type, address, "object");
    LLVMValueRef arguments[] = {object, LLVMGetParam(destroy, 1)};
    call_function(codegen, codegen->drop, arguments, 2);
}

// Creates the function that releases the objects of the fields.
static LLVMValueRef create_destroy(Codegen *codegen, const Structure *structure) {
    LLVMValueRef function = start_destroy(codegen, ".destroy");
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        if (is_counted(field->type)) {
            drop_at(codegen, function,
                    field_address(codegen, structure, LLVMGetParam(function, 0), field));
        }
    }
    if (structure->has_weak_users) {
        LLVMValueRef arguments[] = {LLVMGetParam(function, 0), LLVMGetParam(function, 1)};
        call_function(codegen, codegen->forget_target, arguments, 2);
    }
    LLVMBuildRetVoid(codegen->builder);
    return function;
}

static void declare_structure(Codegen *codegen, Structure *structure) {
    structure->layout = struct_layout(codegen, structure);
    structure->destroy =
        needs_destroy(structure) ? create_destroy(codegen, structure) : NULL;
}

// A case without values is always the same object, a constant of the program: nothing to
// create, and == only compares addresses. Its negative count says never to touch it.
static LLVMValueRef case_constant(Codegen *codegen, const Structure *choice) {
    LLVMValueRef fields[] = {
        int_constant(codegen, -1),
        LLVMConstNull(codegen->object_type),
        int_constant(codegen, choice->index),
    };
    LLVMValueRef object = LLVMConstStructInContext(codegen->context, fields, 3, false);
    LLVMValueRef global = LLVMAddGlobal(codegen->module, LLVMTypeOf(object), ".case");
    LLVMSetInitializer(global, object);
    LLVMSetGlobalConstant(global, true);
    LLVMSetLinkage(global, LLVMPrivateLinkage);
    return global;
}

static void declare_enum(Codegen *codegen, const Structure *enumeration) {
    for (Structure *choice = enumeration->cases; choice != NULL; choice = choice->next) {
        declare_structure(codegen, choice);
        choice->value = choice->fields == NULL ? case_constant(codegen, choice) : NULL;
    }
}

static LLVMValueRef load_case_number(const Codegen *codegen, const Structure *enumeration,
                                     LLVMValueRef object) {
    // The number is at the same place in every case.
    LLVMValueRef address = LLVMBuildStructGEP2(codegen->builder, enumeration->cases->layout,
                                               object, CASE_NUMBER, "case_number");
    return LLVMBuildLoad2(codegen->builder, codegen->int_type, address, "case_number");
}

// --- Functions of the program ---

// The prefix avoids any conflict in the executable: an Azur function named
// malloc becomes azur_fn_malloc there. runtime.c uses azur_rt_.
#define FUNCTION_PREFIX "azur_fn_"

// For example azur_fn_main, or azur_fn_Player.heal for a method: the dot
// keeps it from being confused with a function. An extern function keeps its C name.
// The caller must free the result.
static char *binary_name(const Function *function) {
    const char *prefix = ast_is_extern(function) ? "" : FUNCTION_PREFIX;
    bool is_method = function->receiver != NULL;
    const char *type = is_method ? function->receiver->name : "";
    size_t size = strlen(prefix) + strlen(type) + 1 + function->name.length + 1;
    char *result = allocate(size);
    snprintf(result, size, "%s%s%s%.*s", prefix, type, is_method ? "." : "",
             (int)function->name.length, function->name.start);
    return result;
}

// --- Runtime errors ---

#define MAX_OTHER_ARGUMENTS 3

// Calls a function of runtime.c that can report an error: its first three
// parameters are the file, the line and the column. others holds the following ones.
static LLVMValueRef call_with_position(Codegen *codegen, LLVMValueRef function, Token token,
                                       LLVMValueRef *others, unsigned count) {
    LLVMValueRef arguments[3 + MAX_OTHER_ARGUMENTS] = {
        codegen->file_name,
        int_constant(codegen, token.line),
        int_constant(codegen, token.column),
    };
    for (unsigned i = 0; i < count; i++) {
        arguments[3 + i] = others[i];
    }
    return call_function(codegen, function, arguments, 3 + count);
}

// Leaves the function. The caller will do the same, up to the pcall.
static void return_after_failure(Codegen *codegen) {
    LLVMTypeRef result = LLVMGetReturnType(LLVMGlobalGetValueType(codegen->function));
    if (!codegen->has_pcall) {
        LLVMBuildUnreachable(codegen->builder); // The error has already stopped the program.
    } else if (result == codegen->nothing_type) {
        LLVMBuildRetVoid(codegen->builder);
    } else {
        LLVMBuildRet(codegen->builder, LLVMConstNull(result)); // Nobody will read it.
    }
}

// The most recent variable that owns an object, starting from variable. NULL if there
// is none left in the function.
static Variable *last_owner(const Codegen *codegen, Variable *variable) {
    while (is_in_function(codegen, variable) && !owns_object(variable)) {
        variable = variable->previous;
    }
    return is_in_function(codegen, variable) ? variable : NULL;
}

// Block to go to when an error happens while the function owns the objects of held
// and those of variables. Each block releases a single object, then jumps to the one that
// releases the next ones: so one block serves all the errors that go through it. Without
// pcall, nothing needs to be released.
static LLVMBasicBlockRef failure_block_of(Codegen *codegen, Held *held, Variable *variables) {
    Variable *variable = held == NULL ? last_owner(codegen, variables) : NULL;
    if (!codegen->has_pcall) {
        held = NULL;
        variable = NULL;
    }
    LLVMBasicBlockRef block = held != NULL       ? held->failure
                              : variable != NULL ? variable->failure
                                                 : codegen->failure;
    if (block != NULL) {
        return block;
    }

    LLVMBasicBlockRef current = current_block(codegen);
    block = new_block(codegen, "failure");
    continue_in(codegen, block);
    if (held != NULL) {
        held->failure = block;
        call_function(codegen, codegen->cold_release, &held->object, 1);
        LLVMBuildBr(codegen->builder, failure_block_of(codegen, held->previous, variables));
    } else if (variable != NULL) {
        variable->failure = block;
        LLVMValueRef object = load_owned_object(codegen, variable);
        call_function(codegen, codegen->cold_release, &object, 1);
        LLVMBuildBr(codegen->builder, failure_block_of(codegen, NULL, variable->previous));
    } else {
        codegen->failure = block;
        return_after_failure(codegen);
    }
    continue_in(codegen, current);
    return block;
}

// Block to go to when an error happens here.
static LLVMBasicBlockRef failure_block(Codegen *codegen) {
    return failure_block_of(codegen, codegen->held, codegen->variables);
}

// To call after any function that can fail: if it did, we return to the caller.
// Otherwise, the rest of the code goes in a new block. With no pcall at all in the
// program, an error always stops it: these tests, which slow fib(40) down by 18 %,
// are then useless.
static void leave_if_failed(Codegen *codegen) {
    if (!codegen->has_pcall) {
        return;
    }
    LLVMBasicBlockRef failure = failure_block(codegen);
    LLVMBasicBlockRef valid = new_block(codegen, "valid");
    LLVMTypeRef byte = LLVMInt8TypeInContext(codegen->context); // A C bool.
    LLVMValueRef has_failed =
        LLVMBuildLoad2(codegen->builder, byte, codegen->has_failed, "has_failed");
    LLVMValueRef is_valid = LLVMBuildIsNull(codegen->builder, has_failed, "is_valid");
    LLVMBuildCondBr(codegen->builder, is_valid, valid, failure);
    continue_in(codegen, valid);
}

// If condition is true, reports an error with error_function then leaves the function.
// Otherwise, the rest of the code goes in a new block. details holds the arguments of
// error_function after the position.
static void fail_with_details_if(Codegen *codegen, LLVMValueRef condition,
                                 LLVMValueRef error_function, Token token,
                                 LLVMValueRef *details, unsigned count) {
    LLVMBasicBlockRef failure = failure_block(codegen);
    LLVMBasicBlockRef error = new_block(codegen, "error");
    LLVMBasicBlockRef valid = new_block(codegen, "valid");
    LLVMBuildCondBr(codegen->builder, condition, error, valid);

    continue_in(codegen, error);
    call_with_position(codegen, error_function, token, details, count);
    LLVMBuildBr(codegen->builder, failure);

    continue_in(codegen, valid);
}

static void fail_if(Codegen *codegen, LLVMValueRef condition, LLVMValueRef error_function,
                    Token token) {
    fail_with_details_if(codegen, condition, error_function, token, NULL, 0);
}

// --- Operations ---

// Computes with an LLVM operation that returns two values: the result, and
// a bool that is true on overflow.
static LLVMValueRef checked_operation(Codegen *codegen, const char *intrinsic,
                                      LLVMValueRef left, LLVMValueRef right,
                                      Token token) {
    unsigned id = LLVMLookupIntrinsicID(intrinsic, strlen(intrinsic));
    LLVMValueRef function =
        LLVMGetIntrinsicDeclaration(codegen->module, id, &codegen->int_type, 1);
    LLVMValueRef both = call_function(codegen, function,
                                      (LLVMValueRef[]){left, right}, 2);
    LLVMValueRef result = LLVMBuildExtractValue(codegen->builder, both, 0, "result");
    LLVMValueRef overflow = LLVMBuildExtractValue(codegen->builder, both, 1, "overflow");

    fail_if(codegen, overflow, codegen->overflow_error, token);
    return result;
}

// Shared by // and %: dividing by zero would crash the processor.
static void fail_if_zero(Codegen *codegen, LLVMValueRef divisor, Token token) {
    LLVMValueRef by_zero = LLVMBuildICmp(codegen->builder, LLVMIntEQ, divisor,
                                         int_constant(codegen, 0), "by_zero");
    fail_if(codegen, by_zero, codegen->division_error, token);
}

// The smallest int // -1 would also crash the processor: the result is
// too big by one for an int.
static void fail_if_quotient_too_large(Codegen *codegen, LLVMValueRef left,
                                       LLVMValueRef right, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef is_minimum = LLVMBuildICmp(builder, LLVMIntEQ, left,
                                            int_constant(codegen, INT64_MIN), "is_minimum");
    LLVMValueRef by_minus_one = LLVMBuildICmp(builder, LLVMIntEQ, right,
                                              int_constant(codegen, -1), "by_minus_one");
    LLVMValueRef overflow = LLVMBuildAnd(builder, is_minimum, by_minus_one, "overflow");
    fail_if(codegen, overflow, codegen->overflow_error, token);
}

// The processor rounds toward zero, Azur rounds down: -7 // 2 gives -4 and not
// -3. So 1 must be subtracted when the division is not exact and the result is
// negative.
static LLVMValueRef floor_division(Codegen *codegen, LLVMValueRef left,
                                   LLVMValueRef right, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef zero = int_constant(codegen, 0);
    fail_if_zero(codegen, right, token);
    fail_if_quotient_too_large(codegen, left, right, token);

    LLVMValueRef quotient = LLVMBuildSDiv(builder, left, right, "quotient");
    LLVMValueRef remainder = LLVMBuildSRem(builder, left, right, "remainder");
    LLVMValueRef inexact = LLVMBuildICmp(builder, LLVMIntNE, remainder, zero, "inexact");
    // The exclusive or of two ints is negative if their signs differ.
    LLVMValueRef signs = LLVMBuildXor(builder, left, right, "signs");
    LLVMValueRef negative = LLVMBuildICmp(builder, LLVMIntSLT, signs, zero, "negative");
    LLVMValueRef round_down = LLVMBuildAnd(builder, inexact, negative, "round_down");

    LLVMValueRef lower = LLVMBuildSub(builder, quotient, int_constant(codegen, 1), "lower");
    return LLVMBuildSelect(builder, round_down, lower, quotient, "floor");
}

// Remainder of the division that rounds down. So we always have
// a == (a // b) * b + a % b.
static LLVMValueRef floor_remainder(Codegen *codegen, LLVMValueRef left,
                                    LLVMValueRef right, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef zero = int_constant(codegen, 0);
    fail_if_zero(codegen, right, token);

    // The processor computes the quotient together with the remainder. With the smallest
    // int and -1, this quotient overflows and the program would crash, while the
    // remainder is simply 0. Dividing by 1 also gives a remainder of 0, without this
    // risk: so we replace -1 with 1.
    LLVMValueRef by_minus_one = LLVMBuildICmp(builder, LLVMIntEQ, right,
                                              int_constant(codegen, -1), "by_minus_one");
    LLVMValueRef divisor = LLVMBuildSelect(builder, by_minus_one,
                                           int_constant(codegen, 1), right, "divisor");
    LLVMValueRef remainder = LLVMBuildSRem(builder, left, divisor, "remainder");

    // The processor's remainder has the sign of the dividend, Azur's has the
    // sign of the divisor: -7 % 2 gives 1 and not -1. If the signs differ,
    // adding the divisor fixes it: -1 + 2 = 1. A zero remainder is already right.
    LLVMValueRef inexact = LLVMBuildICmp(builder, LLVMIntNE, remainder, zero, "inexact");
    LLVMValueRef signs = LLVMBuildXor(builder, remainder, right, "signs");
    LLVMValueRef opposite = LLVMBuildICmp(builder, LLVMIntSLT, signs, zero, "opposite");
    LLVMValueRef must_correct = LLVMBuildAnd(builder, inexact, opposite, "must_correct");

    LLVMValueRef corrected = LLVMBuildAdd(builder, remainder, right, "corrected");
    return LLVMBuildSelect(builder, must_correct, corrected, remainder, "floor");
}

static LLVMValueRef int_to_float(Codegen *codegen, LLVMValueRef value) {
    return LLVMBuildSIToFP(codegen->builder, value, codegen->float_type, "float");
}

// Cuts toward zero. A value that is too big, or NaN, is an error: the processor's
// result would be anything.
static LLVMValueRef float_to_int(Codegen *codegen, LLVMValueRef value, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    // -2^63 is the smallest int. 2^63 is just above the biggest one, which has
    // no exact float representation.
    LLVMValueRef lowest = LLVMConstReal(codegen->float_type, -0x1p63);
    LLVMValueRef above = LLVMConstReal(codegen->float_type, 0x1p63);
    LLVMValueRef high_enough = LLVMBuildFCmp(builder, LLVMRealOGE, value, lowest, "high_enough");
    LLVMValueRef low_enough = LLVMBuildFCmp(builder, LLVMRealOLT, value, above, "low_enough");
    LLVMValueRef fits = LLVMBuildAnd(builder, high_enough, low_enough, "fits");
    fail_if(codegen, LLVMBuildNot(builder, fits, "too_large"),
            codegen->conversion_error, token);
    return LLVMBuildFPToSI(builder, value, codegen->int_type, "int");
}

static LLVMValueRef compare(Codegen *codegen, LLVMIntPredicate predicate,
                            LLVMValueRef left, LLVMValueRef right) {
    return LLVMBuildICmp(codegen->builder, predicate, left, right, "comparison");
}

// --- Expressions ---

static LLVMValueRef generate_expression(Codegen *codegen, const Expression *expression);
static LLVMValueRef generate_access(Codegen *codegen, const Expression *access, bool lend);

// Only a call runs code that can change a field or an element.
static bool contains_call(const Expression *expression) {
    if (expression == NULL) {
        return false;
    }
    for (const Expression *argument = expression->arguments; argument != NULL;
         argument = argument->next) {
        if (contains_call(argument) || contains_call(argument->entry_key)) {
            return true;
        }
    }
    return expression->kind == EXPRESSION_CALL ||
           expression->kind == EXPRESSION_METHOD_CALL ||
           contains_call(expression->left) || contains_call(expression->right);
}

// True for a, a.b, a.b[i].c...: as long as no code runs, a keeps these objects
// alive, so there is no need to count them. A weak field, however, keeps nothing alive.
static bool is_path(const Expression *expression) {
    while ((expression->kind == EXPRESSION_FIELD && expression->left->converted == NULL &&
            !expression->field->is_weak) ||
           (expression->kind == EXPRESSION_INDEX && expression->left->converted == NULL &&
            !contains_call(expression->right))) {
        expression = expression->left;
    }
    return expression->kind == EXPRESSION_VARIABLE;
}

// Value used then forgotten, to release with release_operand.
typedef struct {
    LLVMValueRef value;
    bool must_release;
} Operand;

// used_now: no other code runs between this read and the last
// use of the value.
static Operand generate_operand(Codegen *codegen, const Expression *expression,
                                bool used_now) {
    if (used_now && expression->converted == NULL && !reads_variable(expression) &&
        is_path(expression)) {
        return (Operand){generate_access(codegen, expression, true), false};
    }
    bool is_owned = is_counted(ast_value_type(expression)) && !reads_variable(expression);
    LLVMValueRef value = generate_expression(codegen, expression);
    if (is_owned) {
        hold(codegen, value);
    }
    return (Operand){value, is_owned};
}

// Nothing must be able to fail between the release_operand calls of one operation.
static void release_operand(Codegen *codegen, Operand operand) {
    if (operand.must_release) {
        let_go(codegen);
        release(codegen, operand.value);
    }
}

// Like generate_expression, but the caller always owns the result.
static LLVMValueRef generate_owned(Codegen *codegen, const Expression *expression) {
    LLVMValueRef value = generate_expression(codegen, expression);
    if (is_counted(ast_value_type(expression)) && reads_variable(expression)) {
        retain(codegen, value);
    }
    return value;
}

// A string written in the code is a constant of the program, with the same shape as the
// objects of runtime.c (String). Its negative count says never to touch it.
static LLVMValueRef string_constant(Codegen *codegen, const char *text, size_t length) {
    LLVMValueRef fields[] = {
        int_constant(codegen, -1),
        LLVMConstNull(codegen->object_type),
        int_constant(codegen, (int64_t)length),
        LLVMConstStringInContext2(codegen->context, text, length, false),
    };

    LLVMValueRef object = LLVMConstStructInContext(codegen->context, fields, 4, false);
    LLVMValueRef global = LLVMAddGlobal(codegen->module, LLVMTypeOf(object), ".text");
    LLVMSetInitializer(global, object);
    LLVMSetGlobalConstant(global, true);
    LLVMSetLinkage(global, LLVMPrivateLinkage);
    return global;
}

static LLVMValueRef generate_string(Codegen *codegen, Token token) {
    char *text = allocate(token.length);
    size_t length = decode_string(token, text);
    LLVMValueRef constant = string_constant(codegen, text, length);
    free(text);
    return constant;
}

// Continues in end, which we reach from two blocks. Gives first if it is from first_origin,
// second if it is from second_origin.
static LLVMValueRef choose(Codegen *codegen, LLVMBasicBlockRef end, LLVMValueRef first,
                           LLVMBasicBlockRef first_origin, LLVMValueRef second,
                           LLVMBasicBlockRef second_origin) {
    continue_in(codegen, end);
    LLVMValueRef result = LLVMBuildPhi(codegen->builder, LLVMTypeOf(first), "chosen");
    LLVMAddIncoming(result, (LLVMValueRef[]){first, second},
                    (LLVMBasicBlockRef[]){first_origin, second_origin}, 2);
    return result;
}

// and and or: the right part has its own block, skipped if the left one is enough.
static LLVMValueRef generate_logic(Codegen *codegen, const Expression *binary) {
    bool is_and = binary->token.kind == TOKEN_AND;
    LLVMValueRef left = generate_expression(codegen, binary->left);
    LLVMBasicBlockRef left_end = current_block(codegen);
    LLVMBasicBlockRef right_block = new_block(codegen, "right");
    LLVMBasicBlockRef end = new_block(codegen, "end_logic");

    if (is_and) {
        LLVMBuildCondBr(codegen->builder, left, right_block, end);
    } else {
        LLVMBuildCondBr(codegen->builder, left, end, right_block);
    }

    continue_in(codegen, right_block);
    LLVMValueRef right = generate_expression(codegen, binary->right);
    // The right part may have created blocks: so we read the current block again.
    LLVMBasicBlockRef right_end = current_block(codegen);
    LLVMBuildBr(codegen->builder, end);

    // phi picks a value depending on the block we come from. When coming from the
    // left, the result is known: false for and, true for or.
    LLVMValueRef known = LLVMConstInt(codegen->bool_type, !is_and, false);
    return choose(codegen, end, known, left_end, right, right_end);
}

static _Noreturn void stop_on_unknown_operator(Token token) {
    // An operator accepted by the checker but forgotten here.
    diagnostic_report_tool(DIAG_INTERNAL, token_kind_name(token.kind));
    exit(EXIT_FAILURE);
}

static LLVMValueRef generate_float_operation(Codegen *codegen, Token token,
                                             LLVMValueRef left, LLVMValueRef right) {
    LLVMBuilderRef builder = codegen->builder;
    switch (token.kind) {
    case TOKEN_PLUS:
        return LLVMBuildFAdd(builder, left, right, "sum");
    case TOKEN_MINUS:
        return LLVMBuildFSub(builder, left, right, "difference");
    case TOKEN_STAR:
        return LLVMBuildFMul(builder, left, right, "product");
    case TOKEN_SLASH:
        return LLVMBuildFDiv(builder, left, right, "quotient");
    // With NaN, all these comparisons are false (O: "ordered"), except ~=
    // which is true (U: "unordered").
    case TOKEN_EQUAL_EQUAL:
        return LLVMBuildFCmp(builder, LLVMRealOEQ, left, right, "comparison");
    case TOKEN_NOT_EQUAL:
        return LLVMBuildFCmp(builder, LLVMRealUNE, left, right, "comparison");
    case TOKEN_LESS:
        return LLVMBuildFCmp(builder, LLVMRealOLT, left, right, "comparison");
    case TOKEN_LESS_EQUAL:
        return LLVMBuildFCmp(builder, LLVMRealOLE, left, right, "comparison");
    case TOKEN_GREATER:
        return LLVMBuildFCmp(builder, LLVMRealOGT, left, right, "comparison");
    case TOKEN_GREATER_EQUAL:
        return LLVMBuildFCmp(builder, LLVMRealOGE, left, right, "comparison");
    default:
        stop_on_unknown_operator(token);
    }
}

// Space for a value on the stack. The reservation is made at the start of the function:
// in a loop, it would take a new space at each iteration.
static LLVMValueRef reserve_stack(Codegen *codegen, LLVMTypeRef type, const char *name) {
    LLVMBasicBlockRef current = current_block(codegen);
    LLVMBasicBlockRef entry = LLVMGetEntryBasicBlock(codegen->function);
    LLVMPositionBuilder(codegen->builder, entry, LLVMGetFirstInstruction(entry));
    LLVMValueRef slot = LLVMBuildAlloca(codegen->builder, type, name);
    continue_in(codegen, current);
    return slot;
}

static LLVMValueRef enum_text(Codegen *codegen, Structure *enumeration);

// value is borrowed, the string is owned.
static LLVMValueRef generate_string_conversion(Codegen *codegen, const Type *type,
                                               LLVMValueRef value) {
    LLVMValueRef function = type->kind == TYPE_ENUM   ? enum_text(codegen, type->structure)
                            : type->kind == TYPE_FLOAT  ? codegen->string_from_float
                            : type->kind == TYPE_BOOL ? codegen->string_from_bool
                            : type->kind == TYPE_ANY  ? codegen->string_from_any
                                                      : codegen->string_from_int;
    return call_function(codegen, function, &value, 1);
}

static LLVMValueRef concatenate(Codegen *codegen, const LLVMValueRef *strings, unsigned count) {
    LLVMTypeRef type = LLVMArrayType2(codegen->object_type, count);
    LLVMValueRef list = reserve_stack(codegen, type, "parts");
    for (unsigned i = 0; i < count; i++) {
        LLVMValueRef index = int_constant(codegen, i);
        LLVMBuildStore(codegen->builder, strings[i],
                       LLVMBuildGEP2(codegen->builder, codegen->object_type, list, &index, 1,
                                     "part"));
    }
    LLVMValueRef arguments[] = {list, int_constant(codegen, count)};
    return call_function(codegen, codegen->concatenate, arguments, 2);
}

// --- Text of an enum ---

static LLVMValueRef text_constant(Codegen *codegen, const char *text) {
    return string_constant(codegen, text, strlen(text));
}

static LLVMValueRef carried_text(Codegen *codegen, const Type *type, LLVMValueRef value);

static LLVMValueRef optional_text(Codegen *codegen, const Type *type, LLVMValueRef value) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef exists = is_counted(type)
                              ? LLVMBuildIsNotNull(builder, value, "exists")
                              : LLVMBuildExtractValue(builder, value, 0, "exists");
    LLVMBasicBlockRef start = current_block(codegen);
    LLVMBasicBlockRef found = new_block(codegen, "found");
    LLVMBasicBlockRef end = new_block(codegen, "end_text");
    LLVMBuildCondBr(builder, exists, found, end);

    continue_in(codegen, found);
    if (!is_counted(type)) {
        value = LLVMBuildExtractValue(builder, value, 1, "value");
    }
    LLVMValueRef text = carried_text(codegen, type->element, value);
    LLVMBasicBlockRef found_end = current_block(codegen);
    LLVMBuildBr(builder, end);
    return choose(codegen, end, text_constant(codegen, "nil"), start, text, found_end);
}

// Text of a value carried by a case. value is borrowed, the text is owned.
static LLVMValueRef carried_text(Codegen *codegen, const Type *type, LLVMValueRef value) {
    LLVMValueRef quote;
    switch (type->kind) {
    case TYPE_OPTIONAL:
        return optional_text(codegen, type, value);
    case TYPE_STRING:
        quote = text_constant(codegen, "\"");
        return concatenate(codegen, (LLVMValueRef[]){quote, value, quote}, 3);
    case TYPE_INT:
    case TYPE_FLOAT:
    case TYPE_BOOL:
    case TYPE_ANY:
    case TYPE_ENUM:
        return generate_string_conversion(codegen, type, value);
    default: // As for print, a table or a function has no text.
        return text_constant(codegen, "...");
    }
}

// Returns the text of object, which is this case: Circle(2.0).
static void generate_case_text(Codegen *codegen, const Structure *choice, LLVMValueRef object) {
    LLVMValueRef name = string_constant(codegen, choice->name.start, choice->name.length);
    if (choice->fields == NULL) {
        LLVMBuildRet(codegen->builder, name);
        return;
    }
    unsigned count = 2; // The name and the last parenthesis.
    for (const Field *field = choice->fields; field != NULL; field = field->next) {
        count += 2;
    }
    LLVMValueRef *parts = allocate(count * sizeof(LLVMValueRef));
    parts[0] = name;
    for (const Field *field = choice->fields; field != NULL; field = field->next) {
        LLVMValueRef value =
            LLVMBuildLoad2(codegen->builder, llvm_type(codegen, field->type),
                           field_address(codegen, choice, object, field), "carried");
        parts[2 * field->index + 1] = text_constant(codegen, field->index == 0 ? "(" : ", ");
        parts[2 * field->index + 2] = carried_text(codegen, field->type, value);
    }
    parts[count - 1] = text_constant(codegen, ")");
    LLVMValueRef text = concatenate(codegen, parts, count);
    for (const Field *field = choice->fields; field != NULL; field = field->next) {
        release(codegen, parts[2 * field->index + 2]);
    }
    LLVMBuildRet(codegen->builder, text);
    free(parts);
}

// The function that gives the text of any value of this enum, written the first time it is
// needed. It borrows the value, and the caller owns the text.
static LLVMValueRef enum_text(Codegen *codegen, Structure *enumeration) {
    if (enumeration->text != NULL) {
        return enumeration->text;
    }
    LLVMBasicBlockRef current = current_block(codegen);
    LLVMValueRef outer = codegen->function;
    LLVMTypeRef type = LLVMFunctionType(codegen->object_type, &codegen->object_type, 1, false);
    codegen->function = LLVMAddFunction(codegen->module, ".enum_text", type);
    LLVMSetLinkage(codegen->function, LLVMInternalLinkage);
    enumeration->text = codegen->function; // Known now, for an enum that contains itself.

    LLVMBasicBlockRef entry = new_block(codegen, "entry");
    LLVMBasicBlockRef impossible = new_block(codegen, "impossible");
    continue_in(codegen, impossible);
    LLVMBuildUnreachable(codegen->builder);
    continue_in(codegen, entry);
    LLVMValueRef object = LLVMGetParam(codegen->function, 0);
    LLVMValueRef number = load_case_number(codegen, enumeration, object);
    LLVMValueRef choices = LLVMBuildSwitch(codegen->builder, number, impossible, 0);
    for (const Structure *choice = enumeration->cases; choice != NULL; choice = choice->next) {
        LLVMBasicBlockRef block = new_block(codegen, "case");
        LLVMAddCase(choices, int_constant(codegen, choice->index), block);
        continue_in(codegen, block);
        generate_case_text(codegen, choice, object);
    }
    codegen->function = outer;
    continue_in(codegen, current);
    return enumeration->text;
}

// Pieces of a concatenation, from left to right: those of a .. b .. c or of a text. Returns
// their number. parts is NULL to only count them.
static unsigned find_parts(const Expression *expression, const Expression **parts) {
    bool is_joined = expression->kind == EXPRESSION_BINARY &&
                     expression->token.kind == TOKEN_DOT_DOT;
    if (is_joined) {
        unsigned count = find_parts(expression->left, parts);
        return count + find_parts(expression->right, parts != NULL ? parts + count : NULL);
    }
    if (expression->kind != EXPRESSION_TEXT) {
        if (parts != NULL) {
            parts[0] = expression;
        }
        return 1;
    }
    unsigned count = 0;
    for (const Expression *piece = expression->arguments; piece != NULL; piece = piece->next) {
        count += find_parts(piece, parts != NULL ? parts + count : NULL);
    }
    return count;
}

// A piece as a string. In a text, it can be another simple type.
static Operand generate_part(Codegen *codegen, const Expression *part, bool used_now) {
    Operand operand = generate_operand(codegen, part, used_now);
    const Type *type = ast_value_type(part);
    if (type->kind == TYPE_STRING) {
        return operand;
    }
    LLVMValueRef string = generate_string_conversion(codegen, type, operand.value);
    release_operand(codegen, operand);
    hold(codegen, string);
    return (Operand){string, true};
}

// Gluing all the pieces at once avoids creating a useless string at each step.
static LLVMValueRef generate_concatenation(Codegen *codegen, const Expression *expression) {
    unsigned count = find_parts(expression, NULL);
    const Expression **parts = allocate(count * sizeof(Expression *));
    find_parts(expression, parts);

    Operand *operands = allocate(count * sizeof(Operand));
    LLVMValueRef *strings = allocate(count * sizeof(LLVMValueRef));
    for (unsigned i = 0; i < count; i++) {
        bool used_now = true;
        for (unsigned j = i + 1; j < count; j++) {
            used_now = used_now && !contains_call(parts[j]);
        }
        operands[i] = generate_part(codegen, parts[i], used_now);
        strings[i] = operands[i].value;
    }
    LLVMValueRef result = concatenate(codegen, strings, count);
    for (unsigned i = 0; i < count; i++) {
        release_operand(codegen, operands[i]);
    }
    free(strings);
    free(operands);
    free(parts);
    return result;
}

// For == and ~= between objects. nil is the null address: it is different from every table.
static LLVMValueRef generate_object_comparison(Codegen *codegen,
                                               const Expression *binary) {
    Operand left = generate_operand(codegen, binary->left, !contains_call(binary->right));
    Operand right = generate_operand(codegen, binary->right, true);
    LLVMValueRef arguments[] = {left.value, right.value};
    LLVMValueRef result;
    const Type *type = ast_value_type(binary->left);
    if (type->kind == TYPE_STRING) {
        result = call_function(codegen, codegen->string_equal, arguments, 2);
    } else if (type->kind == TYPE_ANY) {
        result = call_function(codegen, codegen->any_equal, arguments, 2);
    } else if (type->kind == TYPE_OPTIONAL && type->element->kind == TYPE_STRING) {
        result = call_function(codegen, codegen->optional_string_equal, arguments, 2);
    } else {
        // As in Lua: two tables are equal if they are the same one.
        result = compare(codegen, LLVMIntEQ, left.value, right.value);
    }
    if (binary->token.kind == TOKEN_NOT_EQUAL) {
        result = LLVMBuildNot(codegen->builder, result, "different");
    }
    release_operand(codegen, left);
    release_operand(codegen, right);
    return result;
}

// For ints and bools.
static LLVMValueRef generate_int_operation(Codegen *codegen, Token token,
                                           LLVMValueRef left, LLVMValueRef right) {
    switch (token.kind) {
    case TOKEN_PLUS:
        return checked_operation(codegen, "llvm.sadd.with.overflow", left, right, token);
    case TOKEN_MINUS:
        return checked_operation(codegen, "llvm.ssub.with.overflow", left, right, token);
    case TOKEN_STAR:
        return checked_operation(codegen, "llvm.smul.with.overflow", left, right, token);
    case TOKEN_SLASH:
        return LLVMBuildFDiv(codegen->builder, int_to_float(codegen, left),
                             int_to_float(codegen, right), "quotient");
    case TOKEN_SLASH_SLASH:
        return floor_division(codegen, left, right, token);
    case TOKEN_PERCENT:
        return floor_remainder(codegen, left, right, token);
    case TOKEN_EQUAL_EQUAL:
        return compare(codegen, LLVMIntEQ, left, right);
    case TOKEN_NOT_EQUAL:
        return compare(codegen, LLVMIntNE, left, right);
    case TOKEN_LESS:
        return compare(codegen, LLVMIntSLT, left, right);
    case TOKEN_LESS_EQUAL:
        return compare(codegen, LLVMIntSLE, left, right);
    case TOKEN_GREATER:
        return compare(codegen, LLVMIntSGT, left, right);
    case TOKEN_GREATER_EQUAL:
        return compare(codegen, LLVMIntSGE, left, right);
    default:
        stop_on_unknown_operator(token);
    }
}

// < <= > >= between strings: we compare to zero what the runtime says of their order.
static LLVMValueRef generate_string_order(Codegen *codegen, const Expression *binary) {
    Operand left = generate_operand(codegen, binary->left, !contains_call(binary->right));
    Operand right = generate_operand(codegen, binary->right, true);
    LLVMValueRef arguments[] = {left.value, right.value};
    LLVMValueRef order = call_function(codegen, codegen->string_compare, arguments, 2);
    release_operand(codegen, right);
    release_operand(codegen, left);
    return generate_int_operation(codegen, binary->token, order, int_constant(codegen, 0));
}

static LLVMValueRef generate_nil_comparison(Codegen *codegen, const Expression *binary) {
    const Expression *compared =
        binary->left->kind == EXPRESSION_NIL ? binary->right : binary->left;
    Operand operand = generate_operand(codegen, compared, true);
    LLVMValueRef is_nil;
    if (is_counted(compared->type)) {
        is_nil = LLVMBuildIsNull(codegen->builder, operand.value, "is_nil");
    } else {
        LLVMValueRef exists =
            LLVMBuildExtractValue(codegen->builder, operand.value, 0, "exists");
        is_nil = LLVMBuildNot(codegen->builder, exists, "is_nil");
    }
    release_operand(codegen, operand);
    return binary->token.kind == TOKEN_EQUAL_EQUAL
               ? is_nil
               : LLVMBuildNot(codegen->builder, is_nil, "exists");
}

// == and ~= between a T? and a T, which the checker converted to a T?, when T is not counted.
// The T always exists, so two nil never meet here.
static LLVMValueRef generate_optional_comparison(Codegen *codegen, const Expression *binary) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef left = generate_expression(codegen, binary->left);
    LLVMValueRef right = generate_expression(codegen, binary->right);
    LLVMValueRef both_exist =
        LLVMBuildAnd(builder, LLVMBuildExtractValue(builder, left, 0, "exists"),
                     LLVMBuildExtractValue(builder, right, 0, "exists"), "both_exist");
    LLVMValueRef left_value = LLVMBuildExtractValue(builder, left, 1, "value");
    LLVMValueRef right_value = LLVMBuildExtractValue(builder, right, 1, "value");
    LLVMValueRef same =
        ast_value_type(binary->left)->element->kind == TYPE_FLOAT
            ? LLVMBuildFCmp(builder, LLVMRealOEQ, left_value, right_value, "same")
            : compare(codegen, LLVMIntEQ, left_value, right_value);
    LLVMValueRef equal = LLVMBuildAnd(builder, both_exist, same, "equal");
    return binary->token.kind == TOKEN_EQUAL_EQUAL
               ? equal
               : LLVMBuildNot(builder, equal, "different");
}

static LLVMValueRef take_from_any(Codegen *codegen, const Type *type, LLVMValueRef any,
                                  Token token);

// left is owned and exists: gives what x or value must give.
static LLVMValueRef keep_left(Codegen *codegen, const Expression *binary, LLVMValueRef left) {
    const Type *type = ast_value_type(binary->left);
    if (type->kind == TYPE_ANY && binary->type->kind != TYPE_ANY) {
        hold(codegen, left);
        LLVMValueRef value = take_from_any(codegen, binary->type, left, binary->left->token);
        let_go(codegen);
        release(codegen, left);
        return value;
    }
    bool must_extract = binary->type->kind != TYPE_OPTIONAL && !is_counted(type);
    return must_extract ? LLVMBuildExtractValue(codegen->builder, left, 1, "value") : left;
}

// x or value, where x is a T? or an any: value is only computed if x is nil. An any that
// holds false also gives value, as in Lua.
static LLVMValueRef generate_default(Codegen *codegen, const Expression *binary) {
    const Type *type = ast_value_type(binary->left);
    LLVMValueRef left = generate_owned(codegen, binary->left);
    LLVMValueRef exists =
        type->kind == TYPE_ANY ? call_function(codegen, codegen->any_is_true, &left, 1)
        : is_counted(type)     ? LLVMBuildIsNotNull(codegen->builder, left, "exists")
                               : LLVMBuildExtractValue(codegen->builder, left, 0, "exists");
    LLVMBasicBlockRef found = new_block(codegen, "found");
    LLVMBasicBlockRef missing = new_block(codegen, "missing");
    LLVMBasicBlockRef end = new_block(codegen, "end_default");
    LLVMBuildCondBr(codegen->builder, exists, found, missing);

    continue_in(codegen, found);
    LLVMValueRef first = keep_left(codegen, binary, left);
    LLVMBasicBlockRef found_end = current_block(codegen);
    LLVMBuildBr(codegen->builder, end);

    continue_in(codegen, missing);
    if (type->kind == TYPE_ANY) {
        release(codegen, left); // It can hold false.
    }
    LLVMValueRef second = generate_owned(codegen, binary->right);
    LLVMBasicBlockRef missing_end = current_block(codegen);
    LLVMBuildBr(codegen->builder, end);
    return choose(codegen, end, first, found_end, second, missing_end);
}

static LLVMValueRef generate_binary(Codegen *codegen, const Expression *binary) {
    Token token = binary->token;
    if (token.kind == TOKEN_OR && ast_value_type(binary->left)->kind != TYPE_BOOL) {
        return generate_default(codegen, binary);
    }
    if (token.kind == TOKEN_AND || token.kind == TOKEN_OR) {
        return generate_logic(codegen, binary);
    }
    if (binary->left->kind == EXPRESSION_NIL || binary->right->kind == EXPRESSION_NIL) {
        return generate_nil_comparison(codegen, binary);
    }
    if (token.kind == TOKEN_DOT_DOT) {
        return generate_concatenation(codegen, binary);
    }
    bool is_equality =
        token.kind == TOKEN_EQUAL_EQUAL || token.kind == TOKEN_NOT_EQUAL;
    if (is_counted(ast_value_type(binary->left))) {
        return is_equality ? generate_object_comparison(codegen, binary)
                           : generate_string_order(codegen, binary);
    }
    if (ast_value_type(binary->left)->kind == TYPE_OPTIONAL) {
        return generate_optional_comparison(codegen, binary);
    }

    LLVMValueRef left = generate_expression(codegen, binary->left);
    LLVMValueRef right = generate_expression(codegen, binary->right);
    if (ast_value_type(binary->left)->kind == TYPE_FLOAT) {
        return generate_float_operation(codegen, token, left, right);
    }
    return generate_int_operation(codegen, token, left, right);
}

// --- Arrays ---

// Position of the fields in Array (runtime.c), after the header.
enum { ARRAY_LENGTH = HEADER_FIELDS, ARRAY_CAPACITY, ARRAY_DATA, ARRAY_FIELDS };

static LLVMValueRef load_array_field(const Codegen *codegen, LLVMValueRef array,
                                     unsigned field) {
    LLVMValueRef address = LLVMBuildStructGEP2(codegen->builder, codegen->array_layout,
                                               array, field, "array_field");
    LLVMTypeRef type = LLVMStructGetTypeAtIndex(codegen->array_layout, field);
    return LLVMBuildLoad2(codegen->builder, type, address, "array_field");
}

// Address of the element index, which must exist. The first one has the number 1.
static LLVMValueRef element_address(const Codegen *codegen, const Type *array_type,
                                    LLVMValueRef array, LLVMValueRef index) {
    LLVMValueRef data = load_array_field(codegen, array, ARRAY_DATA);
    LLVMValueRef offset =
        LLVMBuildSub(codegen->builder, index, int_constant(codegen, 1), "offset");
    return LLVMBuildGEP2(codegen->builder, llvm_type(codegen, array_type->element), data,
                         &offset, 1, "element");
}

// True if index is not between 1 and the length. Unsigned, a single test is enough:
// 0 - 1 and negative numbers become huge.
static LLVMValueRef is_outside(const Codegen *codegen, LLVMValueRef array,
                               LLVMValueRef index) {
    LLVMValueRef length = load_array_field(codegen, array, ARRAY_LENGTH);
    LLVMValueRef offset =
        LLVMBuildSub(codegen->builder, index, int_constant(codegen, 1), "offset");
    return LLVMBuildICmp(codegen->builder, LLVMIntUGE, offset, length, "outside");
}

// Value of access, whose array and index are already computed.
static LLVMValueRef load_element(Codegen *codegen, const Expression *access,
                                 LLVMValueRef array, LLVMValueRef index, bool lend) {
    LLVMValueRef outside = is_outside(codegen, array, index);
    LLVMValueRef details[] = {index, load_array_field(codegen, array, ARRAY_LENGTH)};
    fail_with_details_if(codegen, outside, codegen->outside_error, access->token, details, 2);

    LLVMValueRef value = LLVMBuildLoad2(
        codegen->builder, llvm_type(codegen, access->type),
        element_address(codegen, access->left->type, array, index), "value");
    if (is_counted(access->type) && !lend) {
        retain(codegen, value);
    }
    return value;
}

static LLVMValueRef generate_index(Codegen *codegen, const Expression *access, bool lend) {
    Operand array =
        generate_operand(codegen, access->left, !contains_call(access->right));
    LLVMValueRef index = generate_expression(codegen, access->right);
    LLVMValueRef value = load_element(codegen, access, array.value, index, lend);
    release_operand(codegen, array);
    return value;
}

static LLVMValueRef element_size(const Codegen *codegen, const Type *array_type) {
    return LLVMSizeOf(llvm_type(codegen, array_type->element));
}

static unsigned count_expressions(const Expression *expression) {
    unsigned count = 0;
    for (; expression != NULL; expression = expression->next) {
        count++;
    }
    return count;
}

// Computes all the values of an array before creating it: if one fails, there is
// never a half-filled array to release. The caller owns these values, and must
// free the list.
static LLVMValueRef *generate_entries(Codegen *codegen, const Expression *table) {
    unsigned count = count_expressions(table->arguments);
    LLVMValueRef *values = allocate(count * sizeof(LLVMValueRef));
    unsigned index = 0;
    unsigned held = 0;
    for (const Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        values[index] = generate_owned(codegen, entry);
        if (is_counted(ast_value_type(entry))) {
            hold(codegen, values[index]);
            held++;
        }
        index++;
    }
    for (; held > 0; held--) {
        let_go(codegen); // Nothing can fail anymore before they are stored.
    }
    return values;
}

static LLVMValueRef generate_array(Codegen *codegen, const Expression *table) {
    LLVMValueRef *values = generate_entries(codegen, table);
    unsigned length = count_expressions(table->arguments);
    LLVMValueRef arguments[] = {
        int_constant(codegen, length),
        element_size(codegen, table->type),
        LLVMConstInt(codegen->bool_type, is_counted(table->type->element), false),
    };
    LLVMValueRef array = call_function(codegen, codegen->new_array, arguments, 3);

    for (unsigned i = 0; i < length; i++) {
        LLVMBuildStore(codegen->builder, values[i],
                       element_address(codegen, table->type, array,
                                       int_constant(codegen, i + 1)));
    }
    free(values);
    return array;
}

// --- Dictionaries ---

// Position of the fields read in Dictionary (runtime.c), after the header.
enum { DICTIONARY_LENGTH = HEADER_FIELDS, DICTIONARY_ADDITIONS, DICTIONARY_FIELDS };

static LLVMValueRef load_dictionary_field(const Codegen *codegen, LLVMValueRef dictionary,
                                          unsigned field) {
    LLVMValueRef address = LLVMBuildStructGEP2(codegen->builder, codegen->dictionary_layout,
                                               dictionary, field, "dictionary_field");
    return LLVMBuildLoad2(codegen->builder, codegen->int_type, address, "dictionary_field");
}

// Key of a dictionary, as runtime.c receives it. bits is the int, or the address of the string.
typedef struct {
    LLVMValueRef bits;
    LLVMValueRef is_string;
    Operand operand; // To release after use.
} Key;

static Key text_key(Codegen *codegen, Token name) {
    LLVMValueRef text = string_constant(codegen, name.start, name.length);
    return (Key){LLVMBuildPtrToInt(codegen->builder, text, codegen->int_type, "key"),
                 LLVMConstInt(codegen->bool_type, true, false), {text, false}};
}

static Key int_key(Codegen *codegen, LLVMValueRef value) {
    return (Key){value, LLVMConstInt(codegen->bool_type, false, false), {value, false}};
}

// Key computed by the author, between brackets.
static Key generate_key(Codegen *codegen, const Expression *expression, bool used_now) {
    Operand operand = generate_operand(codegen, expression, used_now);
    Key key = int_key(codegen, operand.value);
    TypeKind kind = ast_value_type(expression)->kind;
    if (kind == TYPE_STRING) {
        key.bits = LLVMBuildPtrToInt(codegen->builder, operand.value, codegen->int_type, "key");
        key.is_string = LLVMConstInt(codegen->bool_type, true, false);
    } else if (kind == TYPE_ANY) {
        call_with_position(codegen, codegen->any_check_key, expression->token,
                           &operand.value, 1);
        leave_if_failed(codegen);
        key.bits = call_function(codegen, codegen->any_key, &operand.value, 1);
        key.is_string = call_function(codegen, codegen->any_is_string, &operand.value, 1);
    }
    key.operand = operand;
    return key;
}

// Key of d[key] or of x.name.
static Key generate_access_key(Codegen *codegen, const Expression *access, bool used_now) {
    return access->kind == EXPRESSION_FIELD
               ? text_key(codegen, access->token)
               : generate_key(codegen, access->right, used_now);
}

// empty is the nil of the wanted type, which is not counted.
static LLVMValueRef make_optional(const Codegen *codegen, LLVMValueRef empty,
                                  LLVMValueRef value) {
    LLVMValueRef exists = LLVMConstInt(codegen->bool_type, true, false);
    LLVMValueRef optional =
        LLVMBuildInsertValue(codegen->builder, empty, exists, 0, "optional");
    return LLVMBuildInsertValue(codegen->builder, optional, value, 1, "optional");
}

// Reads the value of type element stored at address, or gives nil if address is null.
// optional is the type of the result: element followed by ?, or any.
static LLVMValueRef load_optional(Codegen *codegen, const Type *optional,
                                  const Type *element, LLVMValueRef address, bool lend) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef empty = LLVMConstNull(llvm_type(codegen, optional));
    LLVMBasicBlockRef start = current_block(codegen);
    LLVMBasicBlockRef found = new_block(codegen, "found");
    LLVMBasicBlockRef end = new_block(codegen, "end_find");
    LLVMBuildCondBr(builder, LLVMBuildIsNull(builder, address, "is_absent"), end, found);

    continue_in(codegen, found);
    LLVMValueRef value =
        LLVMBuildLoad2(builder, llvm_type(codegen, element), address, "value");
    if (!is_counted(optional)) {
        value = make_optional(codegen, empty, value);
    } else if (!lend) {
        retain(codegen, value);
    }
    LLVMBuildBr(builder, end);
    return choose(codegen, end, empty, start, value, found);
}

// Value of access, whose dictionary and key are already computed.
static LLVMValueRef load_entry(Codegen *codegen, const Expression *access,
                               LLVMValueRef dictionary, Key key, bool lend) {
    LLVMValueRef arguments[] = {dictionary, key.bits, key.is_string};
    LLVMValueRef address = call_function(codegen, codegen->dictionary_find, arguments, 3);
    return load_optional(codegen, access->type, ast_value_type(access->left)->element,
                         address, lend);
}

// d[key], or x.name if x is an any: the value, or nil.
static LLVMValueRef generate_lookup(Codegen *codegen, const Expression *access, bool lend) {
    Operand dictionary =
        generate_operand(codegen, access->left, !contains_call(access->right));
    Key key = generate_access_key(codegen, access, true);
    LLVMValueRef value = load_entry(codegen, access, dictionary.value, key, lend);
    release_operand(codegen, key.operand);
    release_operand(codegen, dictionary);
    return value;
}

// Stores value, which we own. key stays with the caller.
static void set_entry(Codegen *codegen, const Type *type, LLVMValueRef dictionary, Key key,
                      LLVMValueRef value) {
    LLVMValueRef arguments[] = {dictionary, key.bits, key.is_string, value};
    if (type->element->kind == TYPE_ANY) {
        call_function(codegen, codegen->set_any, arguments, 4); // value can be nil.
        return;
    }
    LLVMValueRef address = call_function(codegen, codegen->dictionary_add, arguments, 3);
    replace_value(codegen, type->element, address, value);
}

// position counts the values without a key, which only an any table accepts.
static Key generate_entry_key(Codegen *codegen, const Expression *entry, int64_t *position) {
    if (entry->entry_key != NULL) {
        return generate_key(codegen, entry->entry_key, false);
    }
    if (entry->entry_name.length > 0) {
        return text_key(codegen, entry->entry_name);
    }
    (*position)++;
    return int_key(codegen, int_constant(codegen, *position));
}

// Same principle as generate_entries: everything is computed before creating the dictionary.
static LLVMValueRef generate_dictionary(Codegen *codegen, const Expression *table) {
    const Type *type = table->type;
    bool has_objects = is_counted(type->element);
    unsigned length = count_expressions(table->arguments);
    Key *keys = allocate(length * sizeof(Key));
    LLVMValueRef *values = allocate(length * sizeof(LLVMValueRef));
    unsigned index = 0;
    int64_t position = 0;
    for (const Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        keys[index] = generate_entry_key(codegen, entry, &position);
        values[index] = generate_owned(codegen, entry);
        if (has_objects) {
            hold(codegen, values[index]);
        }
        index++;
    }
    // Nothing can fail anymore. The keys are mixed with the values, but release_operand
    // removes as many below: only the total number counts.
    for (unsigned i = 0; has_objects && i < length; i++) {
        let_go(codegen);
    }

    LLVMValueRef argument = LLVMConstInt(codegen->bool_type, has_objects, false);
    LLVMValueRef dictionary = call_function(codegen, codegen->new_dictionary, &argument, 1);
    for (unsigned i = 0; i < length; i++) {
        set_entry(codegen, type, dictionary, keys[i], values[i]);
        release_operand(codegen, keys[i].operand);
    }
    free(keys);
    free(values);
    return dictionary;
}

// --- Length, unary operators and calls ---

static LLVMValueRef generate_length(Codegen *codegen, const Expression *measured) {
    Operand operand = generate_operand(codegen, measured, true);
    LLVMValueRef length;
    if (measured->type->kind == TYPE_ARRAY) {
        length = load_array_field(codegen, operand.value, ARRAY_LENGTH);
    } else if (measured->type->kind == TYPE_ANY) {
        length = call_with_position(codegen, codegen->any_length, measured->token,
                                    &operand.value, 1);
        leave_if_failed(codegen);
    } else if (measured->type->kind == TYPE_DICTIONARY) {
        length = load_dictionary_field(codegen, operand.value, DICTIONARY_LENGTH);
    } else {
        length = call_function(codegen, codegen->string_length, &operand.value, 1);
    }
    release_operand(codegen, operand);
    return length;
}

static LLVMValueRef generate_unary(Codegen *codegen, const Expression *unary) {
    if (unary->token.kind == TOKEN_HASH) {
        return generate_length(codegen, unary->right);
    }
    LLVMValueRef value = generate_expression(codegen, unary->right);

    if (unary->token.kind == TOKEN_NOT) {
        return LLVMBuildNot(codegen->builder, value, "not");
    }
    if (unary->type->kind == TYPE_FLOAT) {
        return LLVMBuildFNeg(codegen->builder, value, "opposite");
    }
    // -x is 0 - x, which also detects the overflow of the smallest int.
    return checked_operation(codegen, "llvm.ssub.with.overflow",
                             int_constant(codegen, 0), value, unary->token);
}

static LLVMValueRef generate_print(Codegen *codegen, const Expression *argument) {
    Operand operand = generate_operand(codegen, argument, true);
    if (argument->type->kind == TYPE_ENUM) {
        LLVMValueRef text = generate_string_conversion(codegen, argument->type, operand.value);
        LLVMValueRef printed = call_function(codegen, codegen->print_string, &text, 1);
        release(codegen, text);
        release_operand(codegen, operand);
        return printed;
    }
    LLVMValueRef function = argument->type->kind == TYPE_FLOAT    ? codegen->print_float
                            : argument->type->kind == TYPE_BOOL   ? codegen->print_bool
                            : argument->type->kind == TYPE_STRING ? codegen->print_string
                            : argument->type->kind == TYPE_ANY    ? codegen->print_any
                                                            : codegen->print_int;
    LLVMValueRef result = call_function(codegen, function, &operand.value, 1);
    release_operand(codegen, operand);
    return result;
}

// error(message). What follows in the same block is never executed.
static void generate_error(Codegen *codegen, const Expression *call) {
    Operand message = generate_operand(codegen, call->arguments, true);
    call_with_position(codegen, codegen->user_error, call->token, &message.value, 1);
    LLVMBuildBr(codegen->builder, failure_block(codegen));

    continue_in(codegen, new_block(codegen, "after_error"));
    release_operand(codegen, message);
}

// Gives an any to a function of runtime.c.
static LLVMValueRef generate_any_use(Codegen *codegen, LLVMValueRef function,
                                     const Expression *any) {
    Operand operand = generate_operand(codegen, any, true);
    LLVMValueRef result = call_function(codegen, function, &operand.value, 1);
    release_operand(codegen, operand);
    return result;
}

static LLVMValueRef generate_builtin_call(Codegen *codegen, const Expression *call) {
    const Expression *argument = call->arguments;
    if (call->builtin == BUILTIN_TYPE) {
        return generate_any_use(codegen, codegen->any_type, argument);
    }
    if (call->builtin == BUILTIN_STRING) {
        Operand operand = generate_operand(codegen, argument, true);
        LLVMValueRef text = generate_string_conversion(codegen, argument->type, operand.value);
        release_operand(codegen, operand);
        return text;
    }
    if (call->builtin == BUILTIN_PRINT) {
        return generate_print(codegen, argument);
    }
    if (call->builtin == BUILTIN_ERROR) {
        generate_error(codegen, call);
        return NULL;
    }
    LLVMValueRef value = generate_expression(codegen, argument);
    switch (call->builtin) {
    case BUILTIN_INT:
        return float_to_int(codegen, value, call->token);
    case BUILTIN_FLOAT:
        return int_to_float(codegen, value);
    case BUILTIN_STRING:
    case BUILTIN_PRINT:
    case BUILTIN_ERROR:
    case BUILTIN_TYPE:
    case BUILTIN_NONE:
        break;
    }
    return NULL;
}

// --- Extern functions ---

// Address of the bytes of a string. They end with a '\0', as C expects.
static LLVMValueRef string_bytes(const Codegen *codegen, LLVMValueRef string) {
    // Same shape as String in runtime.c: the header, the length, then the bytes.
    LLVMTypeRef fields[] = {codegen->int_type, codegen->object_type, codegen->int_type};
    LLVMTypeRef layout = LLVMStructTypeInContext(codegen->context, fields, 3, false);
    LLVMValueRef after = int_constant(codegen, 1);
    return LLVMBuildGEP2(codegen->builder, layout, string, &after, 1, "bytes");
}

static LLVMValueRef int_to_c_int(Codegen *codegen, LLVMValueRef value, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef result = LLVMBuildTrunc(builder, value, codegen->c_int_type, "c_int");
    // If bits were lost, going back to 64 bits gives a different number.
    LLVMValueRef back = LLVMBuildSExt(builder, result, codegen->int_type, "back");
    fail_if(codegen, compare(codegen, LLVMIntNE, back, value), codegen->c_int_error, token);
    return result;
}

static bool is_optional_pointer(const Type *type) {
    return type->kind == TYPE_OPTIONAL && type->element->kind == TYPE_C_POINTER;
}

// Type of the parameters and of the result of an extern function.
static LLVMTypeRef c_type(const Codegen *codegen, const Type *type) {
    return is_optional_pointer(type) ? codegen->object_type : llvm_type(codegen, type);
}

// The other types have the same shape in C and in Azur.
static LLVMValueRef convert_to_c(Codegen *codegen, const Type *type, LLVMValueRef value,
                                 Token token) {
    if (is_optional_pointer(type)) { // nil already holds the address NULL.
        return LLVMBuildExtractValue(codegen->builder, value, 1, "address");
    }
    switch (type->kind) {
    case TYPE_C_INT:
        return int_to_c_int(codegen, value, token);
    case TYPE_C_STRING:
        return string_bytes(codegen, value);
    default:
        return value;
    }
}

static LLVMValueRef convert_from_c(Codegen *codegen, const Type *type, LLVMValueRef value) {
    if (type != NULL && type->kind == TYPE_C_INT) {
        return LLVMBuildSExt(codegen->builder, value, codegen->int_type, "int");
    }
    if (type != NULL && type->kind == TYPE_C_STRING) {
        return call_function(codegen, codegen->string_from_c, &value, 1);
    }
    if (type != NULL && (type->kind == TYPE_C_POINTER || is_optional_pointer(type))) {
        LLVMValueRef exists = LLVMBuildIsNotNull(codegen->builder, value, "exists");
        LLVMValueRef empty =
            LLVMConstNull(optional_type(codegen, codegen->object_type));
        LLVMValueRef result = LLVMBuildInsertValue(codegen->builder, empty, exists, 0, "");
        return LLVMBuildInsertValue(codegen->builder, result, value, 1, "pointer");
    }
    return value;
}

// --- Functions as values ---
// The value is an object (a closure) that holds the address of the code, then the captured
// variables. The code receives this object as its first argument, before those of the author.

#define CLOSURE_CODE HEADER_FIELDS
#define FIRST_CAPTURE (HEADER_FIELDS + 1)

// Object that holds a shared variable: the function that declares it and those that capture
// it each own the box.
#define BOX_VALUE HEADER_FIELDS

static LLVMTypeRef box_layout(const Codegen *codegen, const Type *type) {
    LLVMTypeRef fields[] = {codegen->int_type, codegen->object_type, llvm_type(codegen, type)};
    return LLVMStructTypeInContext(codegen->context, fields, 3, false);
}

static LLVMValueRef box_address(const Codegen *codegen, const Variable *variable) {
    return LLVMBuildStructGEP2(codegen->builder, box_layout(codegen, variable->type),
                               variable->box, BOX_VALUE, "boxed");
}

// One function for all the boxes that hold an object.
static void generate_box_destroy(Codegen *codegen) {
    codegen->destroy_box = start_destroy(codegen, ".destroy_box");
    Variable box = {.type = &type_string, .box = LLVMGetParam(codegen->destroy_box, 0)};
    drop_at(codegen, codegen->destroy_box, box_address(codegen, &box));
    LLVMBuildRetVoid(codegen->builder);
}

// Puts value, which we own, in a new box.
static void create_box(Codegen *codegen, Variable *variable, LLVMValueRef value) {
    LLVMValueRef arguments[] = {LLVMSizeOf(box_layout(codegen, variable->type)),
                                is_counted(variable->type)
                                    ? codegen->destroy_box
                                    : LLVMConstNull(codegen->object_type)};
    variable->box = call_function(codegen, codegen->new_object, arguments, 2);
    variable->storage = box_address(codegen, variable);
    LLVMBuildStore(codegen->builder, value, variable->storage);
}

// What the closure holds for a captured variable: its box, or its value.
static bool capture_is_counted(const Capture *capture) {
    return capture->inner.is_shared || is_counted(capture->inner.type);
}

static LLVMTypeRef closure_layout(const Codegen *codegen, const Function *lambda) {
    unsigned count = FIRST_CAPTURE;
    for (const Capture *capture = lambda->captures; capture != NULL; capture = capture->next) {
        count++;
    }
    LLVMTypeRef *types = allocate(count * sizeof(LLVMTypeRef));
    types[0] = codegen->int_type;
    types[1] = codegen->object_type;
    types[CLOSURE_CODE] = codegen->object_type;
    unsigned index = FIRST_CAPTURE;
    for (const Capture *capture = lambda->captures; capture != NULL; capture = capture->next) {
        types[index] = capture->inner.is_shared ? codegen->object_type
                                                : llvm_type(codegen, capture->inner.type);
        index++;
    }
    LLVMTypeRef layout = LLVMStructTypeInContext(codegen->context, types, count, false);
    free(types);
    return layout;
}

// Type of the code of a function used as a value.
static LLVMTypeRef closure_code_type(const Codegen *codegen, const Type *type) {
    unsigned count = (unsigned)type->parameter_count + 1;
    LLVMTypeRef *types = allocate(count * sizeof(LLVMTypeRef));
    types[0] = codegen->object_type;
    for (unsigned i = 1; i < count; i++) {
        types[i] = llvm_type(codegen, type->parameters[i - 1]);
    }
    LLVMTypeRef result =
        type->element != NULL ? llvm_type(codegen, type->element) : codegen->nothing_type;
    LLVMTypeRef code = LLVMFunctionType(result, types, count, false);
    free(types);
    return code;
}

// Calls a function used as a value, of this type. arguments starts with the closure.
static LLVMValueRef call_closure(Codegen *codegen, const Type *type, LLVMValueRef *arguments,
                                 unsigned count) {
    LLVMTypeRef fields[] = {codegen->int_type, codegen->object_type, codegen->object_type};
    LLVMTypeRef layout = LLVMStructTypeInContext(codegen->context, fields, 3, false);
    LLVMValueRef address =
        LLVMBuildStructGEP2(codegen->builder, layout, arguments[0], CLOSURE_CODE, "code");
    LLVMValueRef code =
        LLVMBuildLoad2(codegen->builder, codegen->object_type, address, "code");
    return LLVMBuildCall2(codegen->builder, closure_code_type(codegen, type), code, arguments,
                          count, "");
}

// A function that captures nothing: a single object is enough, never counted, like the
// strings written in the code.
static LLVMValueRef closure_constant(Codegen *codegen, LLVMValueRef code) {
    LLVMValueRef fields[] = {int_constant(codegen, -1), LLVMConstNull(codegen->object_type),
                             code};
    LLVMValueRef object = LLVMConstStructInContext(codegen->context, fields, 3, false);
    LLVMValueRef global = LLVMAddGlobal(codegen->module, LLVMTypeOf(object), ".closure");
    LLVMSetInitializer(global, object);
    LLVMSetGlobalConstant(global, true);
    LLVMSetLinkage(global, LLVMPrivateLinkage);
    return global;
}

static LLVMValueRef add_internal_function(Codegen *codegen, const char *name,
                                          LLVMTypeRef type);

// Value of a function designated by its name. Its code does not expect a closure: a small
// function drops it.
static LLVMValueRef generate_named_value(Codegen *codegen, Function *function) {
    if (function->value != NULL) {
        return function->value;
    }
    LLVMTypeRef type = closure_code_type(codegen, function->type);
    LLVMValueRef code = add_internal_function(codegen, FUNCTION_PREFIX ".value", type);
    LLVMBasicBlockRef current = current_block(codegen);
    continue_in(codegen, LLVMAppendBasicBlockInContext(codegen->context, code, "entry"));
    unsigned count = LLVMCountParams(code) - 1;
    LLVMValueRef *arguments = allocate(count * sizeof(LLVMValueRef));
    for (unsigned i = 0; i < count; i++) {
        arguments[i] = LLVMGetParam(code, i + 1);
    }
    LLVMValueRef result = call_function(codegen, function->code, arguments, count);
    free(arguments);
    if (function->type->element != NULL) {
        LLVMBuildRet(codegen->builder, result);
    } else {
        LLVMBuildRetVoid(codegen->builder);
    }
    continue_in(codegen, current);
    function->value = closure_constant(codegen, code);
    return function->value;
}

// Creates the function that releases what the closure holds, or returns null if it holds
// nothing to release. Like create_destroy for structs.
static LLVMValueRef create_closure_destroy(Codegen *codegen, const Function *lambda,
                                           LLVMTypeRef layout) {
    bool is_needed = false;
    for (const Capture *capture = lambda->captures; capture != NULL; capture = capture->next) {
        is_needed = is_needed || capture_is_counted(capture);
    }
    if (!is_needed) {
        return LLVMConstNull(codegen->object_type);
    }
    LLVMBasicBlockRef current = current_block(codegen);
    LLVMValueRef function = start_destroy(codegen, ".destroy");
    unsigned index = FIRST_CAPTURE;
    for (const Capture *capture = lambda->captures; capture != NULL; capture = capture->next) {
        if (capture_is_counted(capture)) {
            drop_at(codegen, function,
                    LLVMBuildStructGEP2(codegen->builder, layout, LLVMGetParam(function, 0),
                                        index, "captured"));
        }
        index++;
    }
    LLVMBuildRetVoid(codegen->builder);
    continue_in(codegen, current);
    return function;
}

static void generate_lambda_code(Codegen *codegen, Function *lambda);

// function(...) ... end: the result is owned.
static LLVMValueRef generate_closure(Codegen *codegen, Function *lambda) {
    generate_lambda_code(codegen, lambda);
    if (lambda->captures == NULL) {
        return closure_constant(codegen, lambda->code);
    }
    LLVMBuilderRef builder = codegen->builder;
    LLVMTypeRef layout = closure_layout(codegen, lambda);
    LLVMValueRef arguments[] = {LLVMSizeOf(layout),
                                create_closure_destroy(codegen, lambda, layout)};
    LLVMValueRef closure = call_function(codegen, codegen->new_object, arguments, 2);
    LLVMBuildStore(builder, lambda->code,
                   LLVMBuildStructGEP2(builder, layout, closure, CLOSURE_CODE, "code"));
    unsigned index = FIRST_CAPTURE;
    for (const Capture *capture = lambda->captures; capture != NULL; capture = capture->next) {
        const Variable *outer = capture->outer;
        LLVMValueRef value = outer->is_shared
                                 ? outer->box
                                 : LLVMBuildLoad2(builder, llvm_type(codegen, outer->type),
                                                  outer->storage, "captured");
        if (capture_is_counted(capture)) {
            retain(codegen, value);
        }
        LLVMBuildStore(builder, value,
                       LLVMBuildStructGEP2(builder, layout, closure, index, "captured"));
        index++;
    }
    return closure;
}

// --- Azur functions given to C ---

static void extend_bools(const Codegen *codegen, LLVMValueRef function, LLVMTypeRef type);

static LLVMTypeRef callback_code_type(const Codegen *codegen, const Type *type) {
    unsigned count = (unsigned)type->parameter_count;
    LLVMTypeRef *types = allocate(count * sizeof(LLVMTypeRef));
    for (unsigned i = 0; i < count; i++) {
        types[i] = c_type(codegen, type->parameters[i]);
    }
    LLVMTypeRef result =
        type->element != NULL ? c_type(codegen, type->element) : codegen->nothing_type;
    LLVMTypeRef code = LLVMFunctionType(result, types, count, false);
    free(types);
    return code;
}

// Does the call with the parameters received from C, and returns the result to C.
static void generate_callback_body(Codegen *codegen, const Type *type, const Type *azur_type,
                                   LLVMValueRef closure, Token token) {
    unsigned count = (unsigned)type->parameter_count + 1;
    LLVMValueRef *values = allocate(count * sizeof(LLVMValueRef));
    values[0] = closure;
    for (unsigned i = 1; i < count; i++) {
        values[i] = convert_from_c(codegen, type->parameters[i - 1],
                                   LLVMGetParam(codegen->function, i - 1));
    }
    LLVMValueRef result = call_closure(codegen, azur_type, values, count);
    for (unsigned i = 1; i < count; i++) {
        if (is_counted(azur_type->parameters[i - 1])) {
            release(codegen, values[i]);
        }
    }
    free(values);
    leave_if_failed(codegen);
    if (type->element == NULL) {
        LLVMBuildRetVoid(codegen->builder);
    } else {
        LLVMBuildRet(codegen->builder, convert_to_c(codegen, type->element, result, token));
    }
}

// Creates the function that C will call. type has the types of C, azur_type those of the
// Azur function, whose closure is a constant. After an error, C goes on until it returns
// to Azur: until then, the function does nothing and gives 0.
static LLVMValueRef generate_callback(Codegen *codegen, const Type *type,
                                      const Type *azur_type, LLVMValueRef closure,
                                      Token token) {
    Codegen outer = *codegen;
    LLVMBasicBlockRef current = current_block(codegen);
    LLVMTypeRef code_type = callback_code_type(codegen, type);
    LLVMValueRef callback =
        add_internal_function(codegen, FUNCTION_PREFIX ".callback", code_type);
    extend_bools(codegen, callback, code_type);
    codegen->function = callback;
    codegen->failure = NULL;
    codegen->held = NULL;
    codegen->variables = NULL;
    continue_in(codegen, new_block(codegen, "entry"));
    leave_if_failed(codegen);
    generate_callback_body(codegen, type, azur_type, closure, token);
    *codegen = outer;
    continue_in(codegen, current);
    return callback;
}

// --- Calls ---

// values holds the arguments, in order.
static LLVMValueRef call_extern(Codegen *codegen, const Expression *call,
                                LLVMValueRef *values, unsigned count) {
    const Expression *argument = call->arguments;
    const Parameter *parameter = call->function->parameters;
    bool is_library = call->function->module->is_library;
    for (unsigned i = 0; i < count; i++) {
        values[i] = parameter->type->kind == TYPE_FUNCTION && !is_library
                        ? generate_callback(codegen, parameter->type, argument->type,
                                            values[i], argument->token)
                        : convert_to_c(codegen, parameter->type, values[i], argument->token);
        argument = argument->next;
        parameter = parameter->next;
    }
    LLVMValueRef result = call_function(codegen, call->function->code, values, count);
    if (codegen->has_callbacks) {
        leave_if_failed(codegen);
    }
    return convert_from_c(codegen, call->function->return_type, result);
}

// Arguments of a call, to release with release_arguments.
typedef struct {
    Operand *operands;
    LLVMValueRef *values;
    unsigned count;
} Arguments;

// If the function is a value, it comes first: this is what its code expects.
static Arguments generate_arguments(Codegen *codegen, const Expression *call) {
    unsigned index = call->left != NULL ? 1 : 0;
    unsigned count = index + count_expressions(call->arguments);
    Arguments arguments = {allocate(count * sizeof(Operand)),
                           allocate(count * sizeof(LLVMValueRef)), count};
    if (call->left != NULL) {
        arguments.operands[0] = generate_operand(codegen, call->left, false);
        arguments.values[0] = arguments.operands[0].value;
    }
    for (const Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        // The called function can change a field: so we do not borrow it.
        arguments.operands[index] = generate_operand(codegen, argument, false);
        arguments.values[index] = arguments.operands[index].value;
        index++;
    }
    return arguments;
}

static void release_arguments(Codegen *codegen, Arguments arguments) {
    for (unsigned i = 0; i < arguments.count; i++) {
        release_operand(codegen, arguments.operands[i]);
    }
    free(arguments.values);
    free(arguments.operands);
}

// Calls a function written in Azur, designated by its name or held by a value.
static LLVMValueRef call_azur(Codegen *codegen, const Expression *call, Arguments arguments) {
    if (call->left == NULL) {
        return call_function(codegen, call->function->code, arguments.values,
                             arguments.count);
    }
    return call_closure(codegen, ast_value_type(call->left), arguments.values,
                        arguments.count);
}

static LLVMValueRef generate_call(Codegen *codegen, const Expression *call) {
    if (call->builtin != BUILTIN_NONE) {
        return generate_builtin_call(codegen, call);
    }
    Arguments arguments = generate_arguments(codegen, call);
    LLVMValueRef result;
    if (call->left == NULL && ast_is_extern(call->function)) {
        result = call_extern(codegen, call, arguments.values, arguments.count);
    } else {
        result = call_azur(codegen, call, arguments);
        leave_if_failed(codegen);
    }
    release_arguments(codegen, arguments);
    return result;
}

// Value of access, whose struct is already computed.
static LLVMValueRef load_field(Codegen *codegen, const Expression *access,
                               LLVMValueRef object, bool lend) {
    LLVMValueRef address =
        field_address(codegen, access->left->type->structure, object, access->field);
    LLVMValueRef value = LLVMBuildLoad2(codegen->builder, llvm_type(codegen, access->type),
                                        address, "value");
    if (access->field->is_weak) {
        value = call_function(codegen, codegen->weak_target, &value, 1);
    }
    if (is_counted(access->type) && !lend) {
        retain(codegen, value);
    }
    return value;
}

// If lend is true, the field is borrowed: access must be a path (is_path).
static LLVMValueRef generate_field(Codegen *codegen, const Expression *access,
                                   bool lend) {
    Operand owner = generate_operand(codegen, access->left, true);
    LLVMValueRef value = load_field(codegen, access, owner.value, lend);
    release_operand(codegen, owner);
    return value;
}

static LLVMValueRef generate_variable(Codegen *codegen, const Expression *expression) {
    const Variable *variable = expression->variable;
    LLVMValueRef value = LLVMBuildLoad2(codegen->builder, llvm_type(codegen, variable->type),
                                        variable->storage, "value");
    // A T? already tested is used as a T.
    bool is_tested = variable->type->kind == TYPE_OPTIONAL &&
                     expression->type->kind != TYPE_OPTIONAL;
    if (is_tested && !is_counted(variable->type)) {
        return LLVMBuildExtractValue(codegen->builder, value, 1, "value");
    }
    return value;
}

// Field, element or file local.
static LLVMValueRef generate_access(Codegen *codegen, const Expression *access, bool lend) {
    if (access->kind != EXPRESSION_VARIABLE &&
        ast_value_type(access->left)->kind == TYPE_DICTIONARY) {
        return generate_lookup(codegen, access, lend);
    }
    if (access->kind == EXPRESSION_INDEX) {
        return generate_index(codegen, access, lend);
    }
    if (access->kind == EXPRESSION_FIELD) {
        return generate_field(codegen, access, lend);
    }
    LLVMValueRef value = generate_variable(codegen, access);
    if (is_counted(access->type) && !lend) {
        retain(codegen, value);
    }
    return value;
}

// The fields missing from the table are nil: the checker guarantees that they are
// T?.
static void set_missing_fields(Codegen *codegen, const Expression *table,
                               LLVMValueRef object) {
    const Structure *structure = table->type->structure;
    for (const Field *field = structure->fields; field != NULL;
         field = field->next) {
        const Expression *entry = table->arguments;
        while (entry != NULL && entry->entry_field != field) {
            entry = entry->next;
        }
        if (entry == NULL) {
            LLVMBuildStore(codegen->builder,
                           LLVMConstNull(llvm_type(codegen, field->type)),
                           field_address(codegen, structure, object, field));
        }
    }
}

// What must be stored in field to give it value. Owns value, and gives an owned
// object.
static LLVMValueRef field_content(Codegen *codegen, const Field *field, LLVMValueRef value) {
    if (!field->is_weak) {
        return value;
    }
    LLVMValueRef weak = call_function(codegen, codegen->weak_from, &value, 1);
    release(codegen, value);
    return weak;
}

static LLVMValueRef generate_struct(Codegen *codegen, const Expression *table) {
    LLVMValueRef *values = generate_entries(codegen, table);
    const Structure *structure = table->type->structure;
    LLVMValueRef destroy = structure->destroy != NULL
                               ? structure->destroy
                               : LLVMConstNull(codegen->object_type);
    LLVMValueRef arguments[] = {LLVMSizeOf(structure->layout), destroy};
    LLVMValueRef object = call_function(codegen, codegen->new_object, arguments, 2);

    unsigned index = 0;
    for (const Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        const Field *field = entry->entry_field;
        LLVMBuildStore(codegen->builder, field_content(codegen, field, values[index]),
                       field_address(codegen, structure, object, field));
        index++;
    }
    if (structure->has_weak_users) {
        LLVMBuildStore(codegen->builder, LLVMConstNull(codegen->object_type),
                       LLVMBuildStructGEP2(codegen->builder, structure->layout, object,
                                           WEAK_FIELD, "weak"));
    }
    free(values);
    set_missing_fields(codegen, table, object);
    return object;
}

// Shape.Circle(2.0): the values are in the order of the fields.
static LLVMValueRef generate_case(Codegen *codegen, const Expression *expression) {
    const Structure *choice = expression->structure;
    if (choice->value != NULL) {
        return choice->value;
    }
    LLVMValueRef *values = generate_entries(codegen, expression);
    LLVMValueRef destroy =
        choice->destroy != NULL ? choice->destroy : LLVMConstNull(codegen->object_type);
    LLVMValueRef arguments[] = {LLVMSizeOf(choice->layout), destroy};
    LLVMValueRef object = call_function(codegen, codegen->new_object, arguments, 2);
    LLVMBuildStore(codegen->builder, int_constant(codegen, choice->index),
                   LLVMBuildStructGEP2(codegen->builder, choice->layout, object, CASE_NUMBER,
                                       "case_number"));
    for (const Field *field = choice->fields; field != NULL; field = field->next) {
        LLVMBuildStore(codegen->builder, values[field->index],
                       field_address(codegen, choice, object, field));
    }
    free(values);
    return object;
}

// Turns a T or nil into a T?.
static LLVMValueRef convert_to_optional(Codegen *codegen, const Expression *expression,
                                        LLVMValueRef value) {
    if (is_counted(expression->converted)) {
        return value; // Already an address, null for nil.
    }
    LLVMValueRef empty = LLVMConstNull(llvm_type(codegen, expression->converted));
    return expression->kind == EXPRESSION_NIL ? empty
                                              : make_optional(codegen, empty, value);
}

// --- any ---

// value is owned, and is not a T?.
static LLVMValueRef put_in_any(Codegen *codegen, const Type *type, LLVMValueRef value) {
    LLVMValueRef function = type->kind == TYPE_INT      ? codegen->any_from_int
                            : type->kind == TYPE_FLOAT  ? codegen->any_from_float
                            : type->kind == TYPE_BOOL   ? codegen->any_from_bool
                            : type->kind == TYPE_STRING ? codegen->any_from_string
                                                        : codegen->any_from_table;
    return call_function(codegen, function, &value, 1);
}

// any is borrowed. The result is owned.
static LLVMValueRef take_from_any(Codegen *codegen, const Type *type, LLVMValueRef any,
                                  Token token) {
    LLVMValueRef function = type->kind == TYPE_INT      ? codegen->any_to_int
                            : type->kind == TYPE_FLOAT  ? codegen->any_to_float
                            : type->kind == TYPE_BOOL   ? codegen->any_to_bool
                            : type->kind == TYPE_STRING ? codegen->any_to_string
                                                        : codegen->any_to_table;
    LLVMValueRef value = call_with_position(codegen, function, token, &any, 1);
    leave_if_failed(codegen);
    return value;
}

// value is owned. A string? is nil when its address is null, like an any.
static LLVMValueRef convert_to_any(Codegen *codegen, const Expression *expression,
                                   LLVMValueRef value) {
    const Type *type = expression->type;
    if (type->kind == TYPE_NIL) {
        return value;
    }
    if (type->kind != TYPE_OPTIONAL) {
        return put_in_any(codegen, type, value);
    }
    if (is_counted(type)) {
        return put_in_any(codegen, type->element, value);
    }

    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef exists = LLVMBuildExtractValue(builder, value, 0, "exists");
    LLVMValueRef content = LLVMBuildExtractValue(builder, value, 1, "content");
    LLVMBasicBlockRef start = current_block(codegen);
    LLVMBasicBlockRef found = new_block(codegen, "found");
    LLVMBasicBlockRef end = new_block(codegen, "end_any");
    LLVMBuildCondBr(builder, exists, found, end);

    continue_in(codegen, found);
    LLVMValueRef any = put_in_any(codegen, type->element, content);
    LLVMBuildBr(builder, end);
    return choose(codegen, end, LLVMConstNull(codegen->object_type), start, any, found);
}

// Checks at runtime that any, which we own, holds the wanted type.
static LLVMValueRef convert_from_any(Codegen *codegen, const Expression *expression,
                                     LLVMValueRef any) {
    const Type *type = expression->converted;
    LLVMValueRef value;
    hold(codegen, any); // An error must release it.
    if (type->kind != TYPE_OPTIONAL) {
        value = take_from_any(codegen, type, any, expression->token);
    } else {
        LLVMValueRef empty = LLVMConstNull(llvm_type(codegen, type));
        LLVMBasicBlockRef start = current_block(codegen);
        LLVMBasicBlockRef found = new_block(codegen, "found");
        LLVMBasicBlockRef end = new_block(codegen, "end_any");
        LLVMValueRef is_nil = LLVMBuildIsNull(codegen->builder, any, "is_nil");
        LLVMBuildCondBr(codegen->builder, is_nil, end, found);

        continue_in(codegen, found);
        value = take_from_any(codegen, type->element, any, expression->token);
        if (!is_counted(type)) {
            value = make_optional(codegen, empty, value);
        }
        LLVMBasicBlockRef found_end = current_block(codegen);
        LLVMBuildBr(codegen->builder, end);
        value = choose(codegen, end, empty, start, value, found_end);
    }
    let_go(codegen);
    release(codegen, any);
    return value;
}

static LLVMValueRef generate_table(Codegen *codegen, const Expression *table) {
    switch (table->type->kind) {
    case TYPE_ARRAY:
        return generate_array(codegen, table);
    case TYPE_DICTIONARY:
        return generate_dictionary(codegen, table);
    default:
        return generate_struct(codegen, table);
    }
}

static LLVMValueRef generate_unconverted(Codegen *codegen, const Expression *expression) {
    switch (expression->kind) {
    case EXPRESSION_INTEGER:
        return int_constant(codegen, expression->token.int_value);
    case EXPRESSION_FLOAT:
        return LLVMConstReal(codegen->float_type, expression->token.float_value);
    case EXPRESSION_STRING:
        return generate_string(codegen, expression->token);
    case EXPRESSION_TEXT:
        return generate_concatenation(codegen, expression);
    case EXPRESSION_FUNCTION:
        return expression->lambda != NULL
                   ? generate_closure(codegen, expression->lambda)
                   : generate_named_value(codegen, expression->function);
    case EXPRESSION_OLD_VALUE:
        return codegen->old_value;
    case EXPRESSION_BOOLEAN:
        return LLVMConstInt(codegen->bool_type,
                            expression->token.kind == TOKEN_TRUE, false);
    case EXPRESSION_VARIABLE:
        return reads_variable(expression) ? generate_variable(codegen, expression)
                                          : generate_access(codegen, expression, false);
    case EXPRESSION_NIL:
        return LLVMConstNull(codegen->object_type);
    case EXPRESSION_UNARY:
        return generate_unary(codegen, expression);
    case EXPRESSION_BINARY:
        return generate_binary(codegen, expression);
    case EXPRESSION_CALL:
    case EXPRESSION_METHOD_CALL:
        return generate_call(codegen, expression);
    case EXPRESSION_TABLE:
        return generate_table(codegen, expression);
    case EXPRESSION_CASE:
        return generate_case(codegen, expression);
    case EXPRESSION_FIELD:
    case EXPRESSION_INDEX:
        return generate_access(codegen, expression, false);
    case EXPRESSION_MISSING:
        break;
    }
    return NULL;
}

static LLVMValueRef generate_expression(Codegen *codegen, const Expression *expression) {
    LLVMValueRef value = generate_unconverted(codegen, expression);
    if (converts_any(expression)) {
        return expression->type->kind == TYPE_ANY ? convert_from_any(codegen, expression, value)
                                                  : convert_to_any(codegen, expression, value);
    }
    return expression->converted != NULL ? convert_to_optional(codegen, expression, value)
                                         : value;
}

// --- Statements ---

static void generate_block(Codegen *codegen, Statement *statement);

// Reserves a slot in memory and stores its first value in it.
static LLVMValueRef create_slot(Codegen *codegen, LLVMTypeRef type,
                                LLVMValueRef value, const char *name) {
    LLVMValueRef slot = reserve_stack(codegen, type, name);
    LLVMBuildStore(codegen->builder, value, slot);
    return slot;
}

// value must be owned, unless variable->is_lent.
static void create_variable(Codegen *codegen, Variable *variable, LLVMValueRef value) {
    if (variable->is_shared) {
        create_box(codegen, variable, value);
    } else {
        variable->storage = create_slot(codegen, llvm_type(codegen, variable->type),
                                        value, "variable");
    }
    LLVMSetValueName2(variable->storage, variable->name.start, variable->name.length);
    variable->failure = NULL; // The same code can be generated twice: see generate_ensures.
    codegen->variables = variable;
}

static void generate_if(Codegen *codegen, Statement *statement) {
    LLVMValueRef condition = generate_expression(codegen, statement->value);
    LLVMBasicBlockRef then_block = new_block(codegen, "then");
    LLVMBasicBlockRef else_block = new_block(codegen, "else");
    LLVMBasicBlockRef end = new_block(codegen, "end_if");
    LLVMBuildCondBr(codegen->builder, condition, then_block, else_block);

    continue_in(codegen, then_block);
    generate_block(codegen, statement->body);
    if (!block_is_finished(codegen)) {
        LLVMBuildBr(codegen->builder, end);
    }

    // Without an else, this block only holds the jump to the end.
    continue_in(codegen, else_block);
    generate_block(codegen, statement->else_body);
    if (!block_is_finished(codegen)) {
        LLVMBuildBr(codegen->builder, end);
    }
    continue_in(codegen, end);
}

// An object received as an argument is borrowed. If it is replaced in the function, the
// variable must own what it contains, like a local.
static void create_parameter(Codegen *codegen, Variable *variable, LLVMValueRef value) {
    variable->is_lent = !variable->is_assigned && !variable->is_shared;
    if (is_counted(variable->type) && !variable->is_lent) {
        retain(codegen, value);
    }
    create_variable(codegen, variable, value);
}

// The variables of a case borrow what object carries: nothing can modify it, and the match
// keeps it alive.
static void generate_case_body(Codegen *codegen, Statement *statement, LLVMValueRef object) {
    Variable *outer = codegen->variables;
    const Structure *choice = statement->value->structure;
    const Field *field = choice->fields;
    for (Parameter *parameter = statement->parameters; parameter != NULL;
         parameter = parameter->next) {
        LLVMValueRef value =
            LLVMBuildLoad2(codegen->builder, llvm_type(codegen, field->type),
                           field_address(codegen, choice, object, field), "carried");
        create_parameter(codegen, &parameter->variable, value);
        field = field->next;
    }
    generate_block(codegen, statement->body);
    if (!block_is_finished(codegen)) {
        release_variables(codegen, outer);
    }
    codegen->variables = outer;
}

// Goes to end if the current block does not already leave.
static void finish_path(const Codegen *codegen, LLVMBasicBlockRef end) {
    if (!block_is_finished(codegen)) {
        LLVMBuildBr(codegen->builder, end);
    }
}

static void generate_match(Codegen *codegen, Statement *statement) {
    Variable *outer = codegen->variables;
    const Expression *matched = statement->value;
    // A variable that never changes already keeps the value alive during the whole match.
    statement->collection.is_lent =
        reads_variable(matched) && !matched->variable->is_assigned;
    LLVMValueRef object = statement->collection.is_lent ? generate_expression(codegen, matched)
                                                        : generate_owned(codegen, matched);
    create_variable(codegen, &statement->collection, object);

    LLVMBasicBlockRef other = new_block(codegen, "else");
    LLVMBasicBlockRef end = new_block(codegen, "end_match");
    LLVMValueRef number = load_case_number(codegen, matched->type->structure, object);
    LLVMValueRef choices = LLVMBuildSwitch(codegen->builder, number, other, 0);
    for (Statement *choice = statement->body; choice != NULL; choice = choice->next) {
        LLVMBasicBlockRef block = new_block(codegen, "case");
        LLVMAddCase(choices, int_constant(codegen, choice->value->structure->index), block);
        continue_in(codegen, block);
        generate_case_body(codegen, choice, object);
        finish_path(codegen, end);
    }
    continue_in(codegen, other);
    if (statement->else_token.length > 0) {
        generate_block(codegen, statement->else_body);
        finish_path(codegen, end);
    } else {
        LLVMBuildUnreachable(codegen->builder); // The checker saw every case.
    }
    continue_in(codegen, end);
    release_variables(codegen, outer);
    codegen->variables = outer;
}

// Start of the body of a loop. Returns the outer loop, to give back to leave_loop.
static Loop enter_loop(Codegen *codegen, LLVMBasicBlockRef next, LLVMBasicBlockRef end) {
    Loop outer = codegen->loop;
    codegen->loop = (Loop){.end = end, .next = next, .variables = codegen->variables};
    return outer;
}

// For break, continue and the end of the body: releases the variables of the body, then
// jumps to target.
static void leave_body(Codegen *codegen, LLVMBasicBlockRef target) {
    release_variables(codegen, codegen->loop.variables);
    LLVMBuildBr(codegen->builder, target);
}

static void leave_loop(Codegen *codegen, Loop outer) {
    if (!block_is_finished(codegen)) {
        leave_body(codegen, codegen->loop.next);
    }
    codegen->variables = codegen->loop.variables;
    codegen->loop = outer;
}

static void generate_loop_body(Codegen *codegen, Statement *body,
                               LLVMBasicBlockRef next, LLVMBasicBlockRef end) {
    Loop outer = enter_loop(codegen, next, end);
    generate_block(codegen, body);
    leave_loop(codegen, outer);
}

static void generate_while(Codegen *codegen, Statement *statement) {
    LLVMBasicBlockRef condition_block = new_block(codegen, "while");
    LLVMBasicBlockRef body = new_block(codegen, "body");
    LLVMBasicBlockRef end = new_block(codegen, "end_while");
    LLVMBuildBr(codegen->builder, condition_block);

    continue_in(codegen, condition_block);
    LLVMValueRef condition = generate_expression(codegen, statement->value);
    LLVMBuildCondBr(codegen->builder, condition, body, end);

    continue_in(codegen, body);
    generate_loop_body(codegen, statement->body, condition_block, end);
    continue_in(codegen, end);
}

// Reads a value of the table walked by a for ... in. The result is owned, because the
// body of the loop can remove this value.
static LLVMValueRef load_loop_value(Codegen *codegen, const Variable *variable,
                                    LLVMValueRef address) {
    LLVMValueRef value = LLVMBuildLoad2(
        codegen->builder, llvm_type(codegen, variable->type), address, "value");
    if (is_counted(variable->type)) {
        retain(codegen, value);
    }
    return value;
}

// first is the value of the first variable, second the address of that of the second.
static void generate_each_body(Codegen *codegen, Statement *statement, LLVMValueRef first,
                               LLVMValueRef second, LLVMBasicBlockRef next,
                               LLVMBasicBlockRef end) {
    Loop outer = enter_loop(codegen, next, end);
    create_variable(codegen, &statement->variable, first);
    if (statement->element.name.length > 0) {
        create_variable(codegen, &statement->element,
                        load_loop_value(codegen, &statement->element, second));
    }
    generate_block(codegen, statement->body);
    leave_loop(codegen, outer);
}

// for i, value in ipairs(t). The length is read again at each iteration: the body can add or
// remove elements.
static void generate_ipairs(Codegen *codegen, Statement *statement, LLVMBasicBlockRef end) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef position =
        create_slot(codegen, codegen->int_type, int_constant(codegen, 0), "position");
    LLVMBasicBlockRef next = new_block(codegen, "next");
    LLVMBasicBlockRef body = new_block(codegen, "body");
    LLVMBuildBr(builder, next);

    continue_in(codegen, next);
    LLVMValueRef table = LLVMBuildLoad2(builder, codegen->object_type,
                                        statement->collection.storage, "table");
    LLVMValueRef index = LLVMBuildLoad2(builder, codegen->int_type, position, "index");
    index = LLVMBuildAdd(builder, index, int_constant(codegen, 1), "index");
    LLVMBuildStore(builder, index, position);

    LLVMValueRef element;
    const Type *type = statement->collection.type;
    if (type->kind == TYPE_ARRAY) {
        LLVMBuildCondBr(builder, is_outside(codegen, table, index), end, body);
        continue_in(codegen, body);
        element = element_address(codegen, type, table, index);
    } else { // An any: we stop at the first missing key.
        LLVMValueRef arguments[] = {table, index,
                                    LLVMConstInt(codegen->bool_type, false, false)};
        element = call_function(codegen, codegen->dictionary_find, arguments, 3);
        LLVMBuildCondBr(builder, LLVMBuildIsNull(builder, element, "is_end"), end, body);
        continue_in(codegen, body);
    }
    generate_each_body(codegen, statement, index, element, next, end);
}

// for key, value in pairs(d). Adding a key could change all the positions:
// it is an error, as in Lua where the result is unpredictable.
static void generate_pairs(Codegen *codegen, Statement *statement, LLVMBasicBlockRef end) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef dictionary = LLVMBuildLoad2(builder, codegen->object_type,
                                             statement->collection.storage, "dictionary");
    LLVMValueRef before = load_dictionary_field(codegen, dictionary, DICTIONARY_ADDITIONS);
    LLVMValueRef position =
        create_slot(codegen, codegen->int_type, int_constant(codegen, 0), "position");
    LLVMBasicBlockRef next = new_block(codegen, "next");
    LLVMBasicBlockRef body = new_block(codegen, "body");
    LLVMBuildBr(builder, next);

    continue_in(codegen, next);
    LLVMValueRef now = load_dictionary_field(codegen, dictionary, DICTIONARY_ADDITIONS);
    fail_if(codegen, compare(codegen, LLVMIntNE, before, now), codegen->added_key_error,
            statement->token);
    LLVMValueRef arguments[] = {dictionary, position};
    LLVMValueRef entry = call_function(codegen, codegen->dictionary_next, arguments, 2);
    LLVMBuildCondBr(builder, LLVMBuildIsNull(builder, entry, "is_end"), end, body);

    // Entry starts with the key, followed by the value: 8 bytes each.
    continue_in(codegen, body);
    LLVMValueRef one = int_constant(codegen, 1);
    LLVMValueRef value = LLVMBuildGEP2(builder, codegen->int_type, entry, &one, 1, "value");
    LLVMValueRef key = statement->variable.type->kind == TYPE_ANY
                           ? call_function(codegen, codegen->any_from_key, &entry, 1)
                           : load_loop_value(codegen, &statement->variable, entry);
    generate_each_body(codegen, statement, key, value, next, end);
}

static void generate_for_each(Codegen *codegen, Statement *statement) {
    Variable *outer = codegen->variables;
    // A hidden variable keeps the table alive, and releases it even after an error.
    create_variable(codegen, &statement->collection,
                    generate_owned(codegen, statement->value));
    LLVMBasicBlockRef end = new_block(codegen, "end_for");
    if (statement->token.length == strlen("ipairs")) {
        generate_ipairs(codegen, statement, end);
    } else {
        generate_pairs(codegen, statement, end);
    }
    continue_in(codegen, end);
    release_variables(codegen, outer);
    codegen->variables = outer;
}

// Bounds of a for, computed only once before the loop.
typedef struct {
    LLVMValueRef start;
    LLVMValueRef step;
    LLVMValueRef runs;      // bool: is there at least one iteration?
    LLVMValueRef remaining; // Number of iterations after the first.
} ForBounds;

// Counting the iterations avoids testing i <= limit: when the limit is the
// biggest int, i would have to go past it to stop, and would overflow.
static ForBounds generate_for_bounds(Codegen *codegen, const Statement *statement) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef zero = int_constant(codegen, 0);
    ForBounds bounds;
    bounds.start = generate_expression(codegen, statement->value);
    LLVMValueRef limit = generate_expression(codegen, statement->limit);
    bounds.step = int_constant(codegen, 1);
    if (statement->step != NULL) {
        bounds.step = generate_expression(codegen, statement->step);
        LLVMValueRef is_zero = compare(codegen, LLVMIntEQ, bounds.step, zero);
        fail_if(codegen, is_zero, codegen->step_error, statement->step->token);
    }

    LLVMValueRef goes_up = compare(codegen, LLVMIntSGT, bounds.step, zero);
    LLVMValueRef low = LLVMBuildSelect(builder, goes_up, bounds.start, limit, "low");
    LLVMValueRef high = LLVMBuildSelect(builder, goes_up, limit, bounds.start, "high");
    bounds.runs = compare(codegen, LLVMIntSLE, low, high);

    // These values are read unsigned (UDiv), so up to 2^64: the gap between
    // the smallest and the biggest int fits in it.
    LLVMValueRef distance = LLVMBuildSub(builder, high, low, "distance");
    LLVMValueRef opposite = LLVMBuildSub(builder, zero, bounds.step, "opposite");
    LLVMValueRef stride = LLVMBuildSelect(builder, goes_up, bounds.step, opposite, "stride");
    bounds.remaining = LLVMBuildUDiv(builder, distance, stride, "remaining");
    return bounds;
}

static void generate_for(Codegen *codegen, Statement *statement) {
    LLVMBuilderRef builder = codegen->builder;
    ForBounds bounds = generate_for_bounds(codegen, statement);
    Variable *outer = codegen->variables;
    LLVMValueRef remaining =
        create_slot(codegen, codegen->int_type, bounds.remaining, "remaining");
    create_variable(codegen, &statement->variable, bounds.start);

    LLVMBasicBlockRef body = new_block(codegen, "for");
    LLVMBasicBlockRef next = new_block(codegen, "next");
    LLVMBasicBlockRef advance = new_block(codegen, "advance");
    LLVMBasicBlockRef end = new_block(codegen, "end_for");
    LLVMBuildCondBr(builder, bounds.runs, body, end);

    continue_in(codegen, body);
    generate_loop_body(codegen, statement->body, next, end);

    continue_in(codegen, next);
    LLVMValueRef left = LLVMBuildLoad2(builder, codegen->int_type, remaining, "left");
    LLVMValueRef is_last = compare(codegen, LLVMIntEQ, left, int_constant(codegen, 0));
    LLVMBuildCondBr(builder, is_last, end, advance);

    continue_in(codegen, advance);
    LLVMBuildStore(builder, LLVMBuildSub(builder, left, int_constant(codegen, 1), "left"),
                   remaining);
    LLVMValueRef counter = LLVMBuildLoad2(builder, codegen->int_type,
                                          statement->variable.storage, "counter");
    LLVMBuildStore(builder, LLVMBuildAdd(builder, counter, bounds.step, "counter"),
                   statement->variable.storage);
    LLVMBuildBr(builder, body);
    continue_in(codegen, end);
    codegen->variables = outer; // The counter no longer exists.
}

// The text is for example "requires n > 0".
static LLVMValueRef contract_text(Codegen *codegen, const Contract *contract) {
    const char *keyword = token_kind_name(contract->keyword.kind);
    size_t size = strlen(keyword) + 1 + contract->text.length + 1;
    char *text = allocate(size);
    snprintf(text, size, "%s %.*s", keyword, (int)contract->text.length,
             contract->text.start);
    LLVMValueRef constant = c_text_constant(codegen, text);
    free(text);
    return constant;
}

// Checks all the contracts of the function that start with keyword.
static void generate_contracts(Codegen *codegen, TokenKind keyword) {
    for (const Contract *contract = codegen->source->contracts; contract != NULL;
         contract = contract->next) {
        if (codegen->checks_contracts && contract->keyword.kind == keyword) {
            LLVMValueRef condition = generate_expression(codegen, contract->condition);
            LLVMValueRef broken = LLVMBuildNot(codegen->builder, condition, "broken");
            LLVMValueRef text = contract_text(codegen, contract);
            fail_with_details_if(codegen, broken, codegen->contract_error, contract->start,
                                 &text, 1);
        }
    }
}

// Checks the ensures right before returning value, which we own.
static void generate_ensures(Codegen *codegen, LLVMValueRef value) {
    Variable *result = &codegen->source->result;
    if (!codegen->checks_contracts || result->type == NULL) {
        return; // No ensures.
    }
    result->storage = create_slot(codegen, llvm_type(codegen, result->type), value, "result");
    bool must_hold = is_counted(result->type);
    if (must_hold) {
        hold(codegen, value);
    }
    generate_contracts(codegen, TOKEN_ENSURES);
    if (must_hold) {
        let_go(codegen);
    }
}

static void generate_return(Codegen *codegen, const Statement *statement) {
    if (statement->value == NULL) {
        generate_contracts(codegen, TOKEN_ENSURES);
        release_variables(codegen, NULL);
        LLVMBuildRetVoid(codegen->builder);
        return;
    }
    // The result first: it may come from a variable released right after.
    LLVMValueRef value = generate_owned(codegen, statement->value);
    generate_ensures(codegen, value);
    release_variables(codegen, NULL);
    LLVMBuildRet(codegen->builder, value);
}

// True for +=, which starts by reading the place it modifies. x += v on a variable is not
// concerned: the parser turns it into x = x + v.
static bool reads_old_value(const Statement *assign) {
    return assign->operator.kind != TOKEN_ASSIGN;
}

static void generate_assign_field(Codegen *codegen, const Statement *assign) {
    const Expression *place = assign->place;
    const Expression *new_value = assign->value;
    Operand owner = generate_operand(codegen, place->left, !contains_call(new_value));
    if (reads_old_value(assign)) {
        codegen->old_value = load_field(codegen, place, owner.value, false);
    }
    LLVMValueRef value = generate_owned(codegen, new_value);
    replace_value(codegen, place->type,
                  field_address(codegen, place->left->type->structure, owner.value,
                                place->field),
                  field_content(codegen, place->field, value));
    release_operand(codegen, owner);
}

// t[i] = value. If the element does not exist, runtime.c adds it or reports an error.
static void set_element(Codegen *codegen, const Expression *place, LLVMValueRef array,
                        LLVMValueRef index, LLVMValueRef value) {
    const Type *array_type = place->left->type;
    LLVMBasicBlockRef append = new_block(codegen, "append");
    LLVMBasicBlockRef store = new_block(codegen, "store");
    LLVMBuildCondBr(codegen->builder, is_outside(codegen, array, index), append, store);

    continue_in(codegen, append);
    LLVMValueRef others[] = {array, index, element_size(codegen, array_type)};
    call_with_position(codegen, codegen->array_append, place->token, others, 3);
    leave_if_failed(codegen);
    LLVMBuildBr(codegen->builder, store);

    // An added element contains zeros, so nil: replacing it releases nothing.
    continue_in(codegen, store);
    replace_value(codegen, place->type, element_address(codegen, array_type, array, index),
                  value);
}

static void generate_assign_index(Codegen *codegen, const Statement *assign) {
    const Expression *place = assign->place;
    const Expression *new_value = assign->value;
    bool used_now = !contains_call(place->right) && !contains_call(new_value);
    Operand array = generate_operand(codegen, place->left, used_now);
    LLVMValueRef index = generate_expression(codegen, place->right);
    if (new_value->kind == EXPRESSION_NIL) {
        LLVMValueRef others[] = {array.value, index};
        call_with_position(codegen, codegen->array_remove, place->token, others, 2);
        leave_if_failed(codegen);
    } else {
        if (reads_old_value(assign)) {
            codegen->old_value = load_element(codegen, place, array.value, index, false);
        }
        LLVMValueRef value = generate_owned(codegen, new_value);
        bool must_hold = is_counted(place->type); // Adding an element can fail.
        if (must_hold) {
            hold(codegen, value);
        }
        set_element(codegen, place, array.value, index, value);
        if (must_hold) {
            let_go(codegen);
        }
    }
    release_operand(codegen, array);
}

// d[key] = value, or d[key] = nil to remove the key. Same for x.name if x is an any.
static void generate_assign_entry(Codegen *codegen, const Statement *assign) {
    const Expression *place = assign->place;
    const Expression *new_value = assign->value;
    const Type *type = ast_value_type(place->left);
    bool calls = contains_call(new_value);
    Operand dictionary =
        generate_operand(codegen, place->left, !calls && !contains_call(place->right));
    Key key = generate_access_key(codegen, place, !calls);
    if (new_value->kind == EXPRESSION_NIL) {
        LLVMValueRef arguments[] = {dictionary.value, key.bits, key.is_string};
        call_function(codegen, codegen->dictionary_remove, arguments, 3);
    } else {
        if (reads_old_value(assign)) {
            codegen->old_value = load_entry(codegen, place, dictionary.value, key, false);
        }
        set_entry(codegen, type, dictionary.value, key,
                  generate_owned(codegen, new_value));
    }
    release_operand(codegen, key.operand);
    release_operand(codegen, dictionary);
}

static void generate_assign(Codegen *codegen, const Statement *statement) {
    const Expression *place = statement->place;
    if (place->kind == EXPRESSION_VARIABLE) {
        replace_value(codegen, place->variable->type, place->variable->storage,
                      generate_owned(codegen, statement->value));
    } else if (ast_value_type(place->left)->kind == TYPE_DICTIONARY) {
        generate_assign_entry(codegen, statement);
    } else if (place->kind == EXPRESSION_FIELD) {
        generate_assign_field(codegen, statement);
    } else {
        generate_assign_index(codegen, statement);
    }
}

static void generate_ignored_call(Codegen *codegen, const Expression *call) {
    LLVMValueRef result = generate_expression(codegen, call);
    if (is_counted(call->type)) {
        release(codegen, result);
    }
}

// Gives value to a pcall variable, or releases it if the author did not name it.
static void keep_or_release(Codegen *codegen, Variable *variable, const Type *type,
                            LLVMValueRef value) {
    if (variable->name.length > 0) {
        create_variable(codegen, variable, value);
    } else if (is_counted(type)) {
        release(codegen, value);
    }
}

// local ok, result, message = pcall(f, a, b). On an error, f has already released its objects and
// returned zeros: nil for an object. An error in the computation of the arguments is not
// caught, as in Lua.
static void generate_pcall(Codegen *codegen, Statement *statement) {
    const Expression *call = statement->value;
    Arguments arguments = generate_arguments(codegen, call);
    call_function(codegen, codegen->begin_pcall, NULL, 0);
    LLVMValueRef result = call_azur(codegen, call, arguments);
    LLVMValueRef message = call_function(codegen, codegen->end_pcall, NULL, 0);
    release_arguments(codegen, arguments);
    if (codegen->has_callbacks) {
        leave_if_failed(codegen); // An abandoned coroutine: see azur_rt_error_state.
    }

    LLVMValueRef ok = LLVMBuildIsNull(codegen->builder, message, "ok");
    const Type *type = call->type;
    if (type->kind != TYPE_NOTHING && type->kind != TYPE_OPTIONAL && !is_counted(type)) {
        LLVMValueRef empty = LLVMConstNull(optional_type(codegen, llvm_type(codegen, type)));
        result = LLVMBuildInsertValue(codegen->builder, empty, result, 1, "result");
        result = LLVMBuildInsertValue(codegen->builder, result, ok, 0, "result");
    }
    keep_or_release(codegen, &statement->variable, &type_bool, ok);
    keep_or_release(codegen, &statement->pcall_result, type, result);
    keep_or_release(codegen, &statement->pcall_message, &type_string, message);
}

static void generate_statement(Codegen *codegen, Statement *statement) {
    switch (statement->kind) {
    case STATEMENT_LOCAL:
        create_variable(codegen, &statement->variable,
                        generate_owned(codegen, statement->value));
        break;
    case STATEMENT_PCALL:
        generate_pcall(codegen, statement);
        break;
    case STATEMENT_ASSIGN:
        generate_assign(codegen, statement);
        break;
    case STATEMENT_CALL:
        generate_ignored_call(codegen, statement->value);
        break;
    case STATEMENT_IF:
        generate_if(codegen, statement);
        break;
    case STATEMENT_MATCH:
        generate_match(codegen, statement);
        break;
    case STATEMENT_CASE: // Only inside a match: see generate_case_body.
        break;
    case STATEMENT_WHILE:
        generate_while(codegen, statement);
        break;
    case STATEMENT_FOR:
        generate_for(codegen, statement);
        break;
    case STATEMENT_FOR_EACH:
        generate_for_each(codegen, statement);
        break;
    case STATEMENT_BREAK:
        leave_body(codegen, codegen->loop.end);
        break;
    case STATEMENT_CONTINUE:
        leave_body(codegen, codegen->loop.next);
        break;
    case STATEMENT_RETURN:
        generate_return(codegen, statement);
        break;
    }
}

static void generate_block(Codegen *codegen, Statement *statement) {
    Variable *outer = codegen->variables;
    for (; statement != NULL; statement = statement->next) {
        generate_statement(codegen, statement);
    }
    // A return or a break has already released the variables before jumping.
    if (!block_is_finished(codegen)) {
        release_variables(codegen, outer);
    }
    codegen->variables = outer;
}

// --- Functions ---

// A bool fits in 1 bit for LLVM, but in a whole byte for C. Without the
// zeroext attribute, the other 7 bits could hold anything. To call
// for any function written in C, or called by C.
static void extend_bools(const Codegen *codegen, LLVMValueRef function, LLVMTypeRef type) {
    const char *name = "zeroext";
    unsigned kind = LLVMGetEnumAttributeKindForName(name, strlen(name));
    LLVMAttributeRef attribute = LLVMCreateEnumAttribute(codegen->context, kind, 0);
    if (LLVMGetReturnType(type) == codegen->bool_type) {
        LLVMAddAttributeAtIndex(function, LLVMAttributeReturnIndex, attribute);
    }
    unsigned count = LLVMCountParams(function);
    for (unsigned i = 0; i < count; i++) {
        if (LLVMTypeOf(LLVMGetParam(function, i)) == codegen->bool_type) {
            // Number 0 is the result: the parameters start at 1.
            LLVMAddAttributeAtIndex(function, i + 1, attribute);
        }
    }
}

// Function of the program, invisible outside it: LLVM can merge it with its calls, or
// remove it.
static LLVMValueRef add_internal_function(Codegen *codegen, const char *name,
                                          LLVMTypeRef type) {
    LLVMValueRef function = LLVMAddFunction(codegen->module, name, type);
    LLVMSetLinkage(function, LLVMInternalLinkage);
    // LLVM would turn "return f(n)" into a loop: an infinite recursion would then run
    // forever, instead of stopping with the error E0210.
    const char *attribute = "disable-tail-calls";
    LLVMAddAttributeAtIndex(function, LLVMAttributeFunctionIndex,
                            LLVMCreateStringAttribute(codegen->context, attribute,
                                                      strlen(attribute), "true", 4));
    return function;
}

static LLVMValueRef add_extern_function(Codegen *codegen, const char *name, LLVMTypeRef type) {
    // A C function can be declared in several files.
    LLVMValueRef function = LLVMGetNamedFunction(codegen->module, name);
    if (function == NULL) {
        function = LLVMAddFunction(codegen->module, name, type);
    }
    extend_bools(codegen, function, type);
    return function;
}

// Declares a function without its body, so it can be called before its definition.
static void declare_function(Codegen *codegen, Function *function) {
    unsigned count = 0;
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        count++;
    }

    LLVMTypeRef *types = allocate(count * sizeof(LLVMTypeRef));
    unsigned index = 0;
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        types[index] = ast_is_extern(function) ? c_type(codegen, parameter->type)
                                               : llvm_type(codegen, parameter->type);
        index++;
    }

    LLVMTypeRef result_type = function->return_type == NULL ? codegen->nothing_type
                              : ast_is_extern(function)
                                  ? c_type(codegen, function->return_type)
                                  : llvm_type(codegen, function->return_type);
    LLVMTypeRef type = LLVMFunctionType(result_type, types, count, false);
    char *name = binary_name(function);
    function->code = ast_is_extern(function)
                         ? add_extern_function(codegen, name, type)
                         : add_internal_function(codegen, name, type);
    free(name);
    free(types);
}

// Gives its place to each captured variable, from the closure received as an argument.
// The closure owns them, and the caller keeps it alive.
static void create_captures(Codegen *codegen, Function *lambda, LLVMValueRef closure) {
    LLVMTypeRef layout = closure_layout(codegen, lambda);
    unsigned index = FIRST_CAPTURE;
    for (Capture *capture = lambda->captures; capture != NULL; capture = capture->next) {
        Variable *variable = &capture->inner;
        LLVMTypeRef type = LLVMStructGetTypeAtIndex(layout, index);
        LLVMValueRef value = LLVMBuildLoad2(
            codegen->builder, type,
            LLVMBuildStructGEP2(codegen->builder, layout, closure, index, "captured"),
            "captured");
        if (variable->is_shared) {
            variable->box = value;
            variable->storage = box_address(codegen, variable);
        } else {
            variable->storage = create_slot(codegen, type, value, "captured");
        }
        index++;
    }
    if (ast_has_local_name(lambda)) { // The function itself is this closure.
        lambda->self.is_lent = true;
        lambda->self.storage = create_slot(codegen, codegen->object_type, closure, "self");
    }
}

static void generate_function(Codegen *codegen, Function *function, bool is_lambda) {
    codegen->file_name = function->module->file_name;
    codegen->function = function->code;
    codegen->source = function;
    codegen->failure = NULL; // It belongs to the previous function.
    codegen->held = NULL;
    codegen->variables = NULL;
    continue_in(codegen, new_block(codegen, "entry"));

    unsigned index = 0;
    if (is_lambda) {
        create_captures(codegen, function, LLVMGetParam(codegen->function, 0));
        index = 1;
    }
    // A parameter can be modified like a local: so it also has its slot.
    for (Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        create_parameter(codegen, &parameter->variable,
                         LLVMGetParam(codegen->function, index));
        index++;
    }

    generate_contracts(codegen, TOKEN_REQUIRES);
    generate_block(codegen, function->body);
    if (block_is_finished(codegen)) {
        return;
    }
    if (function->return_type != NULL) {
        // After an if whose branches all return. The checker
        // guarantees that execution never gets here.
        LLVMBuildUnreachable(codegen->builder);
    } else {
        generate_contracts(codegen, TOKEN_ENSURES);
        release_variables(codegen, NULL); // Only the parameters are left.
        LLVMBuildRetVoid(codegen->builder);
    }
}

// Translates an anonymous function in the middle of the one that contains it, then resumes
// that one where it was.
static void generate_lambda_code(Codegen *codegen, Function *lambda) {
    Codegen outer = *codegen;
    LLVMBasicBlockRef current = current_block(codegen);
    lambda->code = add_internal_function(codegen, FUNCTION_PREFIX ".anonymous",
                                         closure_code_type(codegen, lambda->type));
    generate_function(codegen, lambda, true);
    *codegen = outer;
    continue_in(codegen, current);
}

// --- File locals ---

static void declare_globals(Codegen *codegen, Statement *global) {
    for (; global != NULL; global = global->next) {
        Variable *variable = &global->variable;
        LLVMTypeRef type = llvm_type(codegen, variable->type);
        // The dot avoids a conflict with a runtime or C name, like azur_start.
        size_t size = strlen(".global.") + variable->name.length + 1;
        char *name = allocate(size);
        snprintf(name, size, ".global.%.*s", (int)variable->name.length, variable->name.start);
        LLVMValueRef storage = LLVMAddGlobal(codegen->module, type, name);
        free(name);
        LLVMSetInitializer(storage, LLVMConstNull(type));
        LLVMSetLinkage(storage, LLVMInternalLinkage);
        variable->storage = storage;
    }
}

// An imported module can also have a main function, which is only for itself.
static LLVMValueRef main_function(const Program *program) {
    const Function *function = ast_main_module(program)->functions;
    while (function->receiver != NULL || function->name.length != strlen("main") ||
           memcmp(function->name.start, "main", strlen("main")) != 0) {
        function = function->next; // The checker guarantees that it exists.
    }
    return function->code;
}

// Produces azur_start, which runtime.c calls: it computes the file locals, runs
// the main of the program, then releases these locals.
static void generate_start(Codegen *codegen, const Program *program) {
    LLVMTypeRef type = LLVMFunctionType(codegen->nothing_type, NULL, 0, false);
    codegen->function = LLVMAddFunction(codegen->module, "azur_start", type);
    codegen->source = NULL;
    codegen->variables = NULL;
    codegen->failure = NULL;
    continue_in(codegen, new_block(codegen, "entry"));

    for (const Module *module = program->modules; module != NULL; module = module->next) {
        codegen->file_name = module->file_name;
        for (const Statement *global = module->globals; global != NULL;
             global = global->next) {
            LLVMBuildStore(codegen->builder, generate_owned(codegen, global->value),
                           global->variable.storage);
        }
    }
    call_function(codegen, main_function(program), NULL, 0);
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        for (const Statement *global = module->globals; global != NULL;
             global = global->next) {
            if (is_counted(global->variable.type)) {
                release(codegen, LLVMBuildLoad2(codegen->builder, codegen->object_type,
                                                global->variable.storage, "object"));
            }
        }
    }
    LLVMBuildRetVoid(codegen->builder);
}

// --- Module ---

static LLVMValueRef declare_runtime_function(Codegen *codegen, const char *name,
                                             LLVMTypeRef result, LLVMTypeRef *parameters,
                                             unsigned count) {
    LLVMTypeRef type = LLVMFunctionType(result, parameters, count, false);
    LLVMValueRef function = LLVMAddFunction(codegen->module, name, type);
    extend_bools(codegen, function, type);
    return function;
}

// Function with a single argument, without a result.
static LLVMValueRef declare_action(Codegen *codegen, const char *name, LLVMTypeRef type) {
    return declare_runtime_function(codegen, name, codegen->nothing_type, &type, 1);
}

// Function that can report an error, to call with call_with_position. others
// holds the types of the parameters after the file, the line and the column.
static LLVMValueRef declare_with_position(Codegen *codegen, const char *name,
                                          LLVMTypeRef result,
                                          const LLVMTypeRef *others, unsigned count) {
    LLVMTypeRef parameters[3 + MAX_OTHER_ARGUMENTS] = {
        LLVMPointerTypeInContext(codegen->context, 0), // The file name.
        codegen->int_type,
        codegen->int_type,
    };
    for (unsigned i = 0; i < count; i++) {
        parameters[3 + i] = others[i];
    }
    return declare_runtime_function(codegen, name, result, parameters, 3 + count);
}

static LLVMValueRef declare_error(Codegen *codegen, const char *name) {
    return declare_with_position(codegen, name, codegen->nothing_type, NULL, 0);
}

static void declare_array_functions(Codegen *codegen) {
    LLVMTypeRef integer = codegen->int_type;
    LLVMTypeRef fields[ARRAY_FIELDS] = {integer, codegen->object_type, integer, integer,
                                        LLVMPointerTypeInContext(codegen->context, 0)};
    codegen->array_layout =
        LLVMStructTypeInContext(codegen->context, fields, ARRAY_FIELDS, false);

    LLVMTypeRef creation[] = {integer, integer, codegen->bool_type};
    LLVMTypeRef change[] = {codegen->object_type, integer, integer};
    LLVMTypeRef outside[] = {integer, integer};
    codegen->new_array = declare_runtime_function(codegen, "azur_rt_new_array",
                                                  codegen->object_type, creation, 3);
    codegen->array_append =
        declare_with_position(codegen, "azur_rt_array_append", codegen->nothing_type, change, 3);
    codegen->array_remove =
        declare_with_position(codegen, "azur_rt_array_remove", codegen->nothing_type, change, 2);
    codegen->outside_error = declare_with_position(codegen, "azur_rt_outside", codegen->nothing_type, outside, 2);
}

static void declare_dictionary_functions(Codegen *codegen) {
    LLVMTypeRef integer = codegen->int_type;
    LLVMTypeRef object = codegen->object_type;
    LLVMTypeRef address = LLVMPointerTypeInContext(codegen->context, 0);
    LLVMTypeRef fields[DICTIONARY_FIELDS] = {integer, object, integer, integer};
    codegen->dictionary_layout =
        LLVMStructTypeInContext(codegen->context, fields, DICTIONARY_FIELDS, false);

    LLVMTypeRef with_key[] = {object, integer, codegen->bool_type, object};
    LLVMTypeRef with_position[] = {object, address};
    codegen->new_dictionary =
        declare_runtime_function(codegen, "azur_rt_new_dictionary", object, &codegen->bool_type, 1);
    codegen->dictionary_find =
        declare_runtime_function(codegen, "azur_rt_dictionary_find", address, with_key, 3);
    codegen->dictionary_add =
        declare_runtime_function(codegen, "azur_rt_dictionary_add", address, with_key, 3);
    codegen->dictionary_remove = declare_runtime_function(
        codegen, "azur_rt_dictionary_remove", codegen->nothing_type, with_key, 3);
    codegen->set_any = declare_runtime_function(
        codegen, "azur_rt_dictionary_set_any", codegen->nothing_type, with_key, 4);
    codegen->dictionary_next = declare_runtime_function(
        codegen, "azur_rt_dictionary_next", address, with_position, 2);
    codegen->added_key_error = declare_error(codegen, "azur_rt_added_key");
}

// The azur_rt_any_from_... functions: a value gives an any.
static LLVMValueRef declare_any_from(Codegen *codegen, const char *name, LLVMTypeRef value) {
    return declare_runtime_function(codegen, name, codegen->object_type, &value, 1);
}

// Function that receives an any and can report an error.
static LLVMValueRef declare_any_check(Codegen *codegen, const char *name, LLVMTypeRef result) {
    return declare_with_position(codegen, name, result, &codegen->object_type, 1);
}

static void declare_any_functions(Codegen *codegen) {
    LLVMTypeRef integer = codegen->int_type;
    LLVMTypeRef boolean = codegen->bool_type;
    LLVMTypeRef object = codegen->object_type;
    LLVMTypeRef two_objects[] = {object, object};
    codegen->any_from_int = declare_any_from(codegen, "azur_rt_any_from_int", integer);
    codegen->any_from_float =
        declare_any_from(codegen, "azur_rt_any_from_float", codegen->float_type);
    codegen->any_from_bool = declare_any_from(codegen, "azur_rt_any_from_bool", boolean);
    codegen->any_from_string = declare_any_from(codegen, "azur_rt_any_from_string", object);
    codegen->any_from_table = declare_any_from(codegen, "azur_rt_any_from_table", object);
    codegen->any_from_key = declare_any_from(codegen, "azur_rt_any_from_key", object);
    codegen->any_to_int = declare_any_check(codegen, "azur_rt_any_to_int", integer);
    codegen->any_to_float =
        declare_any_check(codegen, "azur_rt_any_to_float", codegen->float_type);
    codegen->any_to_bool = declare_any_check(codegen, "azur_rt_any_to_bool", boolean);
    codegen->any_to_string = declare_any_check(codegen, "azur_rt_any_to_string", object);
    codegen->any_to_table = declare_any_check(codegen, "azur_rt_any_to_table", object);
    codegen->any_length = declare_any_check(codegen, "azur_rt_any_length", integer);
    codegen->any_check_key =
        declare_any_check(codegen, "azur_rt_any_check_key", codegen->nothing_type);
    codegen->any_key =
        declare_runtime_function(codegen, "azur_rt_any_key", integer, &object, 1);
    codegen->any_is_string =
        declare_runtime_function(codegen, "azur_rt_any_is_string", boolean, &object, 1);
    codegen->any_equal =
        declare_runtime_function(codegen, "azur_rt_any_equal", boolean, two_objects, 2);
    codegen->any_is_true =
        declare_runtime_function(codegen, "azur_rt_any_is_true", boolean, &object, 1);
    codegen->any_type =
        declare_runtime_function(codegen, "azur_rt_any_type", object, &object, 1);
    codegen->string_from_any =
        declare_runtime_function(codegen, "azur_rt_string_from_any", object, &object, 1);
    codegen->print_any = declare_action(codegen, "azur_rt_print_any", object);
}

static void declare_string_functions(Codegen *codegen) {
    LLVMTypeRef string = codegen->object_type;
    LLVMTypeRef two_strings[] = {string, string};
    LLVMTypeRef parts[] = {string, codegen->int_type}; // A list and its length.

    codegen->print_string = declare_action(codegen, "azur_rt_print_string", string);
    codegen->string_from_int = declare_runtime_function(
        codegen, "azur_rt_string_from_int", string, &codegen->int_type, 1);
    codegen->string_from_float = declare_runtime_function(
        codegen, "azur_rt_string_from_float", string, &codegen->float_type, 1);
    codegen->string_from_bool = declare_runtime_function(
        codegen, "azur_rt_string_from_bool", string, &codegen->bool_type, 1);
    codegen->string_length = declare_runtime_function(
        codegen, "azur_rt_string_length", codegen->int_type, &string, 1);
    codegen->string_equal = declare_runtime_function(
        codegen, "azur_rt_string_equal", codegen->bool_type, two_strings, 2);
    codegen->optional_string_equal = declare_runtime_function(
        codegen, "azur_rt_optional_string_equal", codegen->bool_type, two_strings, 2);
    codegen->string_compare = declare_runtime_function(
        codegen, "azur_rt_string_compare", codegen->int_type, two_strings, 2);
    codegen->string_from_c = declare_runtime_function(
        codegen, "azur_rt_string_from_c", string, &string, 1);
    codegen->concatenate = declare_runtime_function(
        codegen, "azur_rt_concatenate", string, parts, 2);
}

static void declare_object_functions(Codegen *codegen) {
    LLVMTypeRef object = codegen->object_type;
    LLVMTypeRef drop_types[] = {object, object};
    LLVMTypeRef creation_types[] = {codegen->int_type, object};

    codegen->destroy = declare_action(codegen, "azur_rt_destroy", object);
    codegen->cold_release = declare_action(codegen, "azur_rt_release", object);
    codegen->weak_from =
        declare_runtime_function(codegen, "azur_rt_weak_from", object, &object, 1);
    codegen->weak_target =
        declare_runtime_function(codegen, "azur_rt_weak_target", object, &object, 1);
    codegen->forget_target = declare_runtime_function(
        codegen, "azur_rt_forget_target", codegen->nothing_type, drop_types, 2);
    codegen->drop = declare_runtime_function(codegen, "azur_rt_drop",
                                             codegen->nothing_type, drop_types, 2);
    codegen->new_object = declare_runtime_function(codegen, "azur_rt_new_object", object,
                                                   creation_types, 2);
}

static void declare_pcall_functions(Codegen *codegen) {
    LLVMTypeRef byte = LLVMInt8TypeInContext(codegen->context); // A C bool.
    codegen->has_failed = LLVMAddGlobal(codegen->module, byte, "azur_rt_has_failed");
    codegen->user_error =
        declare_with_position(codegen, "azur_rt_error", codegen->nothing_type, &codegen->object_type, 1);
    codegen->contract_error =
        declare_with_position(codegen, "azur_rt_contract", codegen->nothing_type, &codegen->object_type, 1);
    codegen->begin_pcall = declare_runtime_function(codegen, "azur_rt_begin_pcall",
                                                    codegen->nothing_type, NULL, 0);
    codegen->end_pcall = declare_runtime_function(codegen, "azur_rt_end_pcall",
                                                  codegen->object_type, NULL, 0);
}

// These declarations must stay identical to those of runtime.c.
static void declare_runtime(Codegen *codegen) {
    codegen->print_int = declare_action(codegen, "azur_rt_print_int", codegen->int_type);
    codegen->print_float =
        declare_action(codegen, "azur_rt_print_float", codegen->float_type);
    codegen->print_bool = declare_action(codegen, "azur_rt_print_bool", codegen->bool_type);

    declare_object_functions(codegen);
    declare_string_functions(codegen);
    declare_array_functions(codegen);
    declare_dictionary_functions(codegen);
    declare_any_functions(codegen);

    codegen->overflow_error = declare_error(codegen, "azur_rt_overflow");
    codegen->division_error = declare_error(codegen, "azur_rt_division_by_zero");
    codegen->step_error = declare_error(codegen, "azur_rt_zero_step");
    codegen->conversion_error = declare_error(codegen, "azur_rt_conversion");
    codegen->c_int_error = declare_error(codegen, "azur_rt_c_int");
    declare_pcall_functions(codegen);
}

// An invalid module always comes from a mistake in this file, not from the
// Azur program. Without this check, LLVM could produce anything.
static bool module_is_valid(const Codegen *codegen) {
    char *message = NULL;
    bool invalid = LLVMVerifyModule(codegen->module, LLVMReturnStatusAction, &message);
    if (invalid) {
        diagnostic_report_tool(DIAG_INTERNAL, message);
    }
    LLVMDisposeMessage(message);
    return !invalid;
}

void codegen_shutdown(void) {
    LLVMShutdown();
}

static void dispose_codegen(Codegen *codegen) {
    LLVMDisposeBuilder(codegen->builder);
    LLVMDisposeModule(codegen->module);
    LLVMContextDispose(codegen->context);
}

// The library contains many functions, most of which are not used.
static bool is_needed(const Function *function) {
    return !function->module->is_library || function->is_called;
}

static void declare_module(Codegen *codegen, Module *module) {
    module->file_name = c_text_constant(codegen, module->file);
    for (Structure *structure = module->structures; structure != NULL;
         structure = structure->next) {
        if (structure->cases != NULL) {
            declare_enum(codegen, structure);
        } else if (structure->alias == NULL) {
            declare_structure(codegen, structure);
        }
    }
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        if (is_needed(function)) {
            declare_function(codegen, function);
        }
    }
    declare_globals(codegen, module->globals);
}

static void generate_functions(Codegen *codegen, const Module *module) {
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        if (is_needed(function) && !ast_is_extern(function)) {
            generate_function(codegen, function, false);
        }
    }
}

// Translates the whole program and checks the result. On success,
// the caller must call dispose_codegen.
static bool generate_module(Codegen *codegen, Program *program) {
    codegen->has_pcall = program->has_pcall;
    codegen->has_callbacks = program->has_callbacks;
    codegen->context = LLVMContextCreate();
    codegen->module = LLVMModuleCreateWithNameInContext("azur", codegen->context);
    codegen->builder = LLVMCreateBuilderInContext(codegen->context);
    codegen->int_type = LLVMInt64TypeInContext(codegen->context);
    codegen->float_type = LLVMDoubleTypeInContext(codegen->context);
    codegen->c_int_type = LLVMInt32TypeInContext(codegen->context);
    codegen->bool_type = LLVMInt1TypeInContext(codegen->context);
    codegen->object_type = LLVMPointerTypeInContext(codegen->context, 0);
    codegen->nothing_type = LLVMVoidTypeInContext(codegen->context);
    declare_runtime(codegen);
    generate_counting(codegen);
    generate_box_destroy(codegen);

    for (Module *module = program->modules; module != NULL; module = module->next) {
        declare_module(codegen, module);
    }
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        generate_functions(codegen, module);
    }
    generate_start(codegen, program);

    if (!module_is_valid(codegen)) {
        dispose_codegen(codegen);
        return false;
    }
    return true;
}

bool codegen_print_llvm(Program *program) {
    Codegen codegen = {.checks_contracts = true};
    if (!generate_module(&codegen, program)) {
        return false;
    }
    char *text = LLVMPrintModuleToString(codegen.module);
    fputs(text, stdout);
    LLVMDisposeMessage(text);
    dispose_codegen(&codegen);
    return true;
}

// --- Object file ---

// Describes the machine that will run the program: here, the one of the compiler.
// Returns NULL after printing a message.
static LLVMTargetMachineRef create_machine(bool release) {
    LLVMInitializeNativeTarget();
    LLVMInitializeNativeAsmPrinter();

    char *triple = LLVMGetDefaultTargetTriple();
    char *message = NULL;
    LLVMTargetRef target = NULL;
    LLVMTargetMachineRef machine = NULL;
    if (LLVMGetTargetFromTriple(triple, &target, &message)) {
        diagnostic_report_tool(DIAG_INTERNAL, message);
        LLVMDisposeMessage(message);
    } else {
        // "generic": the executable also works on an older processor.
        // PIC is required by the default executable format on Linux.
        machine = LLVMCreateTargetMachine(target, triple, "generic", "",
                                          release ? LLVMCodeGenLevelAggressive
                                                  : LLVMCodeGenLevelLess,
                                          LLVMRelocPIC,
                                          LLVMCodeModelDefault);
    }
    LLVMDisposeMessage(triple);
    return machine;
}

// O1 removes most of the useless code while compiling fast. O3 looks for everything that can
// speed the program up.
static bool optimize(Codegen *codegen, LLVMTargetMachineRef machine, bool release) {
    LLVMPassBuilderOptionsRef options = LLVMCreatePassBuilderOptions();
    LLVMErrorRef error = LLVMRunPasses(codegen->module, release ? "default<O3>" : "default<O1>",
                                       machine, options);
    LLVMDisposePassBuilderOptions(options);

    if (error != LLVMErrorSuccess) {
        char *message = LLVMGetErrorMessage(error);
        diagnostic_report_tool(DIAG_INTERNAL, message);
        LLVMDisposeErrorMessage(message);
        return false;
    }
    return true;
}

static bool write_object(Codegen *codegen, LLVMTargetMachineRef machine,
                         const char *object_path) {
    char *message = NULL;
    if (LLVMTargetMachineEmitToFile(machine, codegen->module, object_path,
                                    LLVMObjectFile, &message)) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, message);
        LLVMDisposeMessage(message);
        return false;
    }
    return true;
}

bool codegen_write_object(Program *program, const char *object_path, bool release) {
    Codegen codegen = {.checks_contracts = !release};
    if (!generate_module(&codegen, program)) {
        return false;
    }

    bool success = false;
    LLVMTargetMachineRef machine = create_machine(release);
    if (machine != NULL) {
        // The optimizer needs the sizes and alignments of this machine.
        LLVMTargetDataRef layout = LLVMCreateTargetDataLayout(machine);
        LLVMSetModuleDataLayout(codegen.module, layout);
        LLVMDisposeTargetData(layout);
        char *triple = LLVMGetTargetMachineTriple(machine);
        LLVMSetTarget(codegen.module, triple);
        LLVMDisposeMessage(triple);

        success = optimize(&codegen, machine, release) &&
                  write_object(&codegen, machine, object_path);
        LLVMDisposeTargetMachine(machine);
    }
    dispose_codegen(&codegen);
    return success;
}
