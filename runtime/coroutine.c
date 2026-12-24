// Role: the coroutines of std/coroutine.
// Receives: the calls of runtime/std/coroutine.azr, which checks the status first.
// Produces: coroutines, objects counted like the others.
//
// Each coroutine has its own stack: yield leaves the calls in progress there, and goes back
// to the stack of whoever called resume. ucontext, from the C library, changes stacks.

// Makes mmap flags and ucontext visible.
#define _GNU_SOURCE

#include "runtime.h"

#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>

// Reserved, but only used little by little: Linux gives each page at its first use.
#define STACK_SIZE ((size_t)4 * 1024 * 1024)

typedef enum { SUSPENDED, RUNNING, NORMAL, DEAD } Status;

// An Azur function used as a value: see "Functions as values" in codegen.c.
typedef struct {
    Object object;
    void (*code)(Object *closure);
} Closure;

typedef struct Coroutine Coroutine;
struct Coroutine {
    Object object;
    int64_t unused; // The field that Azur sees: see Handle in coroutine.azr.
    Status status;
    Closure *body;  // NULL once dead.
    char *stack;    // NULL before the first resume and once dead. Starts with the guard.
    ucontext_t here;    // Where the coroutine stopped.
    ucontext_t resumer; // Where to go back to.
    Coroutine *previous; // The one that resumed it, or NULL.
    char *previous_guard;
    int64_t pcall_depth; // Number of pcall in progress in the coroutine.
    Object *value;       // The any on its way from one side to the other.
};

static Coroutine *current; // NULL outside of any coroutine.
// Creating a stack is slow: the last one that was freed serves again.
static char *spare_stack;

// --- Stacks ---

static char *new_stack(void) {
    if (spare_stack != NULL) {
        char *stack = spare_stack;
        spare_stack = NULL;
        return stack;
    }
    void *stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    // Writing in the guard causes the SIGSEGV that runtime.c recognizes.
    if (stack == MAP_FAILED || mprotect(stack, AZUR_GUARD_SIZE, PROT_NONE) != 0) {
        azur_rt_out_of_memory();
    }
    return stack;
}

static void free_stack(char *stack) {
    if (spare_stack == NULL) {
        spare_stack = stack;
    } else {
        munmap(stack, STACK_SIZE);
    }
}

// --- Switching ---

// First function on the stack of a coroutine. Never returns.
static void run_body(void) {
    Coroutine *coroutine = current;
    coroutine->body->code(&coroutine->body->object);
    coroutine->status = DEAD;
    swapcontext(&coroutine->here, &coroutine->resumer);
}

static void prepare_stack(Coroutine *coroutine) {
    coroutine->stack = new_stack();
    getcontext(&coroutine->here);
    coroutine->here.uc_stack.ss_sp = coroutine->stack;
    coroutine->here.uc_stack.ss_size = STACK_SIZE;
    coroutine->here.uc_link = NULL;
    makecontext(&coroutine->here, run_body, 0);
}

// Runs the coroutine until it stops. The pcall of the resumer also catch its errors, so
// their number is added to its own.
static void switch_to(Coroutine *coroutine) {
    int64_t depth = azur_rt_pcall_depth;
    coroutine->previous = current;
    coroutine->previous_guard = azur_rt_stack_guard;
    if (current != NULL) {
        current->status = NORMAL;
    }
    current = coroutine;
    coroutine->status = RUNNING;
    azur_rt_stack_guard = coroutine->stack;
    azur_rt_pcall_depth = depth + coroutine->pcall_depth;

    swapcontext(&coroutine->resumer, &coroutine->here);

    coroutine->pcall_depth = azur_rt_pcall_depth - depth;
    azur_rt_pcall_depth = depth;
    azur_rt_stack_guard = coroutine->previous_guard;
    current = coroutine->previous;
    if (current != NULL) {
        current->status = RUNNING;
    }
}

// --- Freeing ---

// The calls in progress on the stack hold objects. The yield where the coroutine stopped
// returns as if an error had happened, which no pcall catches: each call then releases its
// objects, as usual, down to the first one.
static void cancel(Coroutine *coroutine) {
    ErrorState saved = azur_rt_error_state;
    bool had_failed = azur_rt_has_failed;
    azur_rt_error_state = (ErrorState){.is_cancelled = true};
    azur_rt_has_failed = true;
    switch_to(coroutine);
    azur_rt_error_state = saved;
    azur_rt_has_failed = had_failed;
}

// Of the type Destroy.
static void destroy_coroutine(Object *object, Object **dead) {
    Coroutine *coroutine = (Coroutine *)object;
    if (coroutine->stack != NULL) {
        cancel(coroutine);
        free_stack(coroutine->stack);
    }
    azur_rt_drop(&coroutine->body->object, dead);
}

// --- Called by coroutine.azr ---

Coroutine *azur_rt_coroutine_new(Closure *body) {
    Coroutine *coroutine =
        (Coroutine *)azur_rt_new_object(sizeof(Coroutine), destroy_coroutine);
    memset((char *)coroutine + sizeof(Object), 0, sizeof(Coroutine) - sizeof(Object));
    azur_rt_retain(&body->object);
    coroutine->body = body;
    return coroutine;
}

String *azur_rt_coroutine_status(const Coroutine *coroutine) {
    const char *names[] = {"suspended", "running", "normal", "dead"};
    // A program can write a table with the same fields, without going through create.
    bool is_real = coroutine->object.destroy == destroy_coroutine;
    const char *name = is_real ? names[coroutine->status] : "invalid";
    return azur_rt_copy_bytes(name, strlen(name));
}

// The coroutine must be suspended. If it fails, azur_rt_has_failed is true on return.
Object *azur_rt_coroutine_resume(Coroutine *coroutine, Object *value) {
    if (coroutine->stack == NULL) {
        prepare_stack(coroutine);
    } else {
        azur_rt_retain(value);
        coroutine->value = value;
    }
    switch_to(coroutine);
    if (coroutine->status == DEAD) {
        azur_rt_release(&coroutine->body->object);
        coroutine->body = NULL;
        free_stack(coroutine->stack);
        coroutine->stack = NULL;
    }
    Object *result = coroutine->value;
    coroutine->value = NULL;
    return result;
}

// Must be called in a coroutine.
Object *azur_rt_coroutine_yield(Object *value) {
    Coroutine *coroutine = current;
    azur_rt_retain(value);
    coroutine->value = value;
    coroutine->status = SUSPENDED;
    swapcontext(&coroutine->here, &coroutine->resumer);
    Object *result = coroutine->value;
    coroutine->value = NULL;
    return result;
}

bool azur_rt_in_coroutine(void) {
    return current != NULL;
}
