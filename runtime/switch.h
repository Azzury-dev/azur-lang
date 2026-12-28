// Role: a second stack, for a coroutine.
// Receives: the function to run on it.
// Produces: a way to go from one stack to the other.
//
// There is one version per system, switch_linux.c and switch_windows.c: the Makefile takes the
// right one.

#ifndef AZUR_SWITCH_H
#define AZUR_SWITCH_H

#include <stddef.h>

// Reserved, but only used little by little.
#define AZUR_STACK_SIZE ((size_t)4 * 1024 * 1024)

typedef struct Stack Stack;

// body starts at the first enter. When it returns, the stack is left for the last time.
Stack *azur_stack_new(void (*body)(void));

// Goes on the stack, until it is left.
void azur_stack_enter(Stack *stack);

// Goes back to the last enter of this stack. To call from this stack only.
void azur_stack_leave(Stack *stack);

// The body must have returned. Creating a stack is slow: the last one freed serves again.
void azur_stack_free(Stack *stack);

#endif
