// Role: a second stack, for a coroutine, on Windows. See switch.h.
// Receives: the function to run on it.
// Produces: a way to go from one stack to the other, with the fibers of Windows.

#include "switch.h"

#include "platform_windows.h"
#include "runtime.h"

#include <stdbool.h>
#include <stdlib.h>
#include <windows.h>

struct Stack {
    void *fiber;
    void (*body)(void);
    void *resumer; // The fiber to go back to.
};

static Stack *spare_stack;

// First function of the fiber. A fiber that returned would end the program: this one waits for
// another body instead.
static void CALLBACK run_bodies(void *data) {
    Stack *stack = data;
    azur_sys_reserve_stack();
    while (true) {
        stack->body();
        SwitchToFiber(stack->resumer);
    }
}

Stack *azur_stack_new(void (*body)(void)) {
    Stack *stack = spare_stack;
    spare_stack = NULL;
    if (stack == NULL) {
        stack = malloc(sizeof(Stack));
        // Windows only gives the memory as it is used. The flag keeps the settings of the
        // floating point numbers separate.
        void *fiber = stack != NULL ? CreateFiberEx(0, AZUR_STACK_SIZE, FIBER_FLAG_FLOAT_SWITCH,
                                                    run_bodies, stack)
                                    : NULL;
        if (fiber == NULL) {
            azur_rt_out_of_memory();
        }
        stack->fiber = fiber;
    }
    stack->body = body;
    return stack;
}

void azur_stack_enter(Stack *stack) {
    // Only a fiber can start another one.
    if (!IsThreadAFiber() && ConvertThreadToFiberEx(NULL, FIBER_FLAG_FLOAT_SWITCH) == NULL) {
        azur_rt_out_of_memory();
    }
    stack->resumer = GetCurrentFiber();
    SwitchToFiber(stack->fiber);
}

void azur_stack_leave(Stack *stack) {
    SwitchToFiber(stack->resumer);
}

void azur_stack_free(Stack *stack) {
    if (spare_stack == NULL) {
        spare_stack = stack;
    } else {
        DeleteFiber(stack->fiber);
        free(stack);
    }
}
