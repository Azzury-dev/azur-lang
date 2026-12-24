// Rôle : réécrire un source avec une présentation régulière, pour azur fmt.
// Reçoit : le texte d'un fichier .azr que le parser accepte.
// Produit : le même programme, avec les mêmes commentaires et d'autres espaces.

#ifndef AZUR_FORMAT_H
#define AZUR_FORMAT_H

#include <stddef.h>

typedef struct {
    char *bytes; // À libérer avec free.
    size_t length;
    size_t capacity;
} FormattedText;

// Ne change que des espaces et des lignes vides. S'arrête avec une erreur interne
// plutôt que de rendre un texte qui aurait un autre sens.
FormattedText format_source(const char *source, size_t length);

#endif
