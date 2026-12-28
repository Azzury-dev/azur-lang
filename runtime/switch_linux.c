// Role: a second stack, for a coroutine, on Linux. See switch.h.
// Receives: the function to run on it.
// Produces: a way to go from one stack to the other, with ucontext, from the C library.

// Makes mmap flags and ucontext visible.
#define _GNU_SOURCE

#include "switch.h"

#include "runtime.h"
#include "platform_linux.h"

#include <sys/mman.h>
#include <ucontext.h>

// Stored at the end of the memory of the stack, where the calls start.
struct Stack {
    char *memory; // Starts with the guard.
    void (*body)(void);
    ucontext_t here;    // Where the stack was left.
    ucontext_t resumer; // Where to go back to.
};

static Stack *entered; // The last one, only to start its body.
static Stack *spare_stack;

// Linux gives each page at its first use.
static Stack *map_stack(void) {
    char *memory = mmap(NULL, AZUR_STACK_SIZE, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    // Writing in the guard causes the SIGSEGV that platform_linux.c recognizes.
    if (memory == MAP_FAILED || mprotect(memory, AZUR_GUARD_SIZE, PROT_NONE) != 0) {
        azur_rt_out_of_memory();
    }
    Stack *stack = (Stack *)(memory + AZUR_STACK_SIZE) - 1;
    stack->memory = memory;
    return stack;
}

// First function on the stack. Never returns.
static void run_body(void) {
    Stack *stack = entered;
    stack->body();
    azur_stack_leave(stack);
}

Stack *azur_stack_new(void (*body)(void)) {
    Stack *stack = spare_stack;
    spare_stack = NULL;
    if (stack == NULL) {
        stack = map_stack();
    }
    stack->body = body;
    getcontext(&stack->here);
    stack->here.uc_stack.ss_sp = stack->memory;
    stack->here.uc_stack.ss_size = (size_t)((char *)stack - stack->memory);
    stack->here.uc_link = NULL;
    makecontext(&stack->here, run_body, 0);
    return stack;
}

void azur_stack_enter(Stack *stack) {
    char *previous_guard = azur_sys_stack_guard;
    azur_sys_stack_guard = stack->memory;
    entered = stack;
    swapcontext(&stack->resumer, &stack->here);
    azur_sys_stack_guard = previous_guard;
}

void azur_stack_leave(Stack *stack) {
    swapcontext(&stack->here, &stack->resumer);
}

void azur_stack_free(Stack *stack) {
    if (spare_stack == NULL) {
        spare_stack = stack;
    } else {
        munmap(stack->memory, AZUR_STACK_SIZE);
    }
}
