// Role: allocate memory in the compiler.
// Receives: a size in bytes.
// Produces: memory filled with zeros, to free with free.

#ifndef AZUR_MEMORY_H
#define AZUR_MEMORY_H

#include <stddef.h>

// Never returns NULL: if memory runs out, the compiler stops with a
// message. So no step has to test for this case.
void *allocate(size_t size);

#endif
