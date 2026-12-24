// Rôle : réserver de la mémoire dans le compilateur.
// Reçoit : une taille en octets.
// Produit : de la mémoire remplie de zéros, à libérer avec free.

#ifndef AZUR_MEMORY_H
#define AZUR_MEMORY_H

#include <stddef.h>

// Ne renvoie jamais NULL : si la mémoire manque, le compilateur s'arrête avec un
// message. Aucune étape n'a donc à tester ce cas.
void *allocate(size_t size);

#endif
