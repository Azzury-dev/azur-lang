// Role: helps checker.c to propose a close name after a mistake, "did you mean ...?".
// Receives: the wrong name, then every name that would be possible.
// Produces: the closest one, if it is close enough.

#include "checker_internal.h"

// Beyond that, we suggest nothing: this allows a fixed-size array.
#define MAX_SUGGESTION_LENGTH 64

static int min(int a, int b) {
    return a < b ? a : b;
}

// Minimum number of letters to add, remove or replace to go from a
// to b (Levenshtein distance). Both names have at most
// MAX_SUGGESTION_LENGTH letters.
static int name_distance(Token a, Token b) {
    // row[j]: distance between the letters of a already read and the first j of b.
    int row[MAX_SUGGESTION_LENGTH + 1];
    for (size_t j = 0; j <= b.length; j++) {
        row[j] = (int)j;
    }

    for (size_t i = 1; i <= a.length; i++) {
        int diagonal = row[0]; // row[j - 1] of the previous row.
        row[0] = (int)i;
        for (size_t j = 1; j <= b.length; j++) {
            int above = row[j];
            int replace = diagonal + (a.start[i - 1] == b.start[j - 1] ? 0 : 1);
            row[j] = min(replace, min(above, row[j - 1]) + 1);
            diagonal = above;
        }
    }
    return row[b.length];
}

Suggestion start_suggestion(Token wanted) {
    // About one mistake per three letters: beyond that, the suggested name would
    // have little to do with it.
    int maximum = ((int)wanted.length + 1) / 3;
    return (Suggestion){.wanted = wanted, .best_distance = maximum + 1};
}

void consider_name(Suggestion *suggestion, Token candidate) {
    if (candidate.length == 0 || // A hidden variable.
        suggestion->wanted.length > MAX_SUGGESTION_LENGTH ||
        candidate.length > MAX_SUGGESTION_LENGTH) {
        return;
    }
    int distance = name_distance(suggestion->wanted, candidate);
    if (distance < suggestion->best_distance) {
        suggestion->best = candidate;
        suggestion->best_distance = distance;
    }
}
